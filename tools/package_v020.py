# Copyright (c) 2026 guardiancrow. MIT.
"""Check an isolated product build, or assemble candidates from a clean commit."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_v020 import ROOT, LEDGER, read, sha, verify

PROFILE = ROOT / "packaging/public/profile-v020.json"
EXTERNAL = set("""
bcrypt.dll d3d11.dll dwmapi.dll dxgi.dll gdi32.dll kernel32.dll ole32.dll
oleaut32.dll shell32.dll user32.dll msvcp140.dll msvcp140_atomic_wait.dll
vcruntime140.dll vcruntime140_1.dll
""".split())


def git(*args):
    return subprocess.check_output(["git", "--no-optional-locks", *args], cwd=ROOT)


def inspect(run, plan):
    build = run / "build"
    rows = json.loads(subprocess.check_output([
        "pwsh", "-NoProfile", "-File", ROOT / "tools/inspect_v020.ps1", build]))
    binaries = {row["path"]: row for row in rows}
    expected = set(plan["productRuntimeDlls"])
    if binaries.keys() != expected | {"clipss2.exe"}:
        raise ValueError("Unexpected app-local binary set")
    for name in expected:
        if sha(run / "installed" / plan["targetTriplet"] / "bin" / name) != binaries[name]["sha256"]:
            raise ValueError(f"Installed DLL mismatch: {name}")
    pending = ["clipss2.exe"]
    visited = set()
    while pending:
        name = pending.pop()
        if name in visited:
            continue
        visited.add(name)
        for dll in binaries[name]["imports"]:
            dll = dll.lower()
            if dll in expected:
                pending.append(dll)
            elif dll not in EXTERNAL and not dll.startswith("api-ms-win-"):
                raise ValueError(f"Unapproved external import: {dll}")
    if visited != binaries.keys():
        raise ValueError("Portable inventory differs from the PE dependency closure")
    return binaries


def properties(values):
    return [{"name": "clipss2:" + key, "value": value} for key, value in values.items()]


def make_bom(plan, binaries, identity):
    components = []
    for item in plan["packages"]:
        name = item["name"]
        details = {"role": item["role"], "vcpkgPortTree": item["portTree"]}
        spec = plan.get("libjpegTurbo" if name == "libjpeg-turbo" else name, {})
        for key in ("commit", "tree", "archiveSha512", "backportCommit", "patchSha256"):
            if key in spec:
                details[key] = spec[key]
        component = {"type": "library", "bom-ref": "vcpkg:" + name, "name": name,
                     "version": item["version"], "properties": properties(details)}
        if "licenseExpression" in spec:
            component["licenses"] = [{"expression": spec["licenseExpression"]}]
        if "source" in spec:
            component["externalReferences"] = [{"type": "vcs", "url": spec["source"]}]
        components.append(component)
    for item in plan["managed"]:
        components.append({"type": "library", "bom-ref": "managed:" + item["name"],
                           "name": item["name"], "version": item["commit"],
                           "properties": properties({"role": item["role"]})})
    dependencies = []
    for name, row in binaries.items():
        ref = "file:" + name
        hashes = [{"alg": "SHA-256", "content": row["sha256"].lower()}]
        if name == "clipss2.exe":
            app = {"type": "application", "bom-ref": ref, "name": "clipss2",
                   "version": "0.2.0", "hashes": hashes}
        else:
            components.append({"type": "file", "bom-ref": ref, "name": name, "hashes": hashes})
        dependencies.append({"ref": ref, "dependsOn": [
            "file:" + dll.lower() for dll in row["imports"] if dll.lower() in binaries]})
    return {"bomFormat": "CycloneDX", "specVersion": "1.6", "version": 1,
            "metadata": {"component": app, "properties": properties({
                "buildIdentitySha256": sha(identity), "sourceInputsSha256": sha(LEDGER),
                "profileSha256": sha(PROFILE)})},
            "components": components, "dependencies": dependencies}


def write_json(path, data):
    with path.open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(data, stream, indent=2)
        stream.write("\n")


def write_source(source, commit):
    blobs = {}
    for entry in git("ls-tree", "-rz", commit).split(b"\0")[:-1]:
        header, path = entry.split(b"\t", 1)
        mode, kind, oid = header.split()
        if mode not in (b"100644", b"100755") or kind != b"blob":
            raise ValueError("Unsupported source entry")
        blobs[path.decode()] = oid.decode()
    with subprocess.Popen(["git", "cat-file", "--batch"], cwd=ROOT,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc, \
            zipfile.ZipFile(source, "x", compression=zipfile.ZIP_DEFLATED) as bundle:
        for name, oid in blobs.items():
            proc.stdin.write((oid + "\n").encode())
            proc.stdin.flush()
            actual, kind, size = proc.stdout.readline().split()
            data = proc.stdout.read(int(size))
            if actual.decode() != oid or kind != b"blob" or proc.stdout.read(1) != b"\n":
                raise ValueError("Unexpected Git blob response")
            bundle.writestr(name, data)
        proc.stdin.close()
        if proc.wait():
            raise ValueError("Git blob export failed")
    with zipfile.ZipFile(source) as bundle:
        if bundle.namelist() != list(blobs):
            raise ValueError("Source archive inventory mismatch")
        for name, oid in blobs.items():
            data = bundle.read(name)
            digest = hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest()
            if digest != oid:
                raise ValueError(f"Source differs from Git blob: {name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, required=True)
    parser.add_argument("--check", action="store_true", help="Verify a private rehearsal ZIP only")
    args = parser.parse_args()
    run = args.run.resolve(strict=True)
    binding = verify(run)
    if read(run / "dependency-binding.json") != binding:
        raise ValueError("Build inputs changed since configuration")
    profile = read(PROFILE)
    plan = read(LEDGER)
    if (profile["profileId"] != "clipss2-release-v020" or profile["architecture"] != "AMD64"
            or profile["configuration"] != "Release" or profile["schemaVersion"] != 1
            or profile["baselineProfile"] != "packaging/public/profile-sec-maint-v013-5.json"
            or profile["scope"] != binding["scope"] or profile["version"] != binding["version"]
            or profile["productRuntimeDlls"] != plan["productRuntimeDlls"]
            or profile["binaryReleaseApproved"] or profile["publicDistributionAllowed"]
            or profile["runtimeBundled"] or profile["ownerAcceptance"] != "PENDING"
            or ROOT / profile["dependencyInputs"] != LEDGER):
        raise ValueError("Unexpected release profile")
    if (profile["portableArchive"] != "clipss2-0.2.0-windows-x64-portable.zip"
            or profile["sourceArchive"] != "clipss2-0.2.0-source-{commit12}.zip"):
        raise ValueError("Unexpected archive name")
    binaries = inspect(run, plan)
    if read(run / "linked-product.json") != dict(binding, exeSha256=binaries["clipss2.exe"]["sha256"]):
        raise ValueError("Product differs from the linked executable")
    payload = {name: run / "build" / name for name in binaries}
    baseline = read(ROOT / "packaging/public/profile-sec-maint-v013-5.json")
    expected = [{"path": row["path"], "source": row["source"].replace("packaging/v013/", "packaging/v020/")}
                for row in baseline["documents"]]
    if profile["documents"] != expected:
        raise ValueError("Document allowlist mismatch")
    for row in expected:
        payload[row["path"]] = ROOT / row["source"]
    identity = dict(binding, profileSha256=sha(PROFILE), binaries=list(binaries.values()),
                    runtimeBundled=False, releaseApproved=False, ownerAcceptance="PENDING",
                    documents={name: sha(path) for name, path in payload.items() if name not in binaries})
    if not args.check:
        commit = git("rev-parse", "HEAD").decode().strip()
        tree = git("rev-parse", "HEAD^{tree}").decode().strip()
        if git("status", "--porcelain") or binding.get("sourceCommit") != commit or binding.get("sourceTree") != tree:
            raise ValueError("A clean build of the current commit is required")
    if args.check:
        output = Path(tempfile.mkdtemp(prefix="rehearsal-", dir=run))
    else:
        output = run / "candidate"
        output.mkdir()
    identity_path = output / "BUILD-IDENTITY.json"
    write_json(identity_path, identity)
    sbom_path = output / "SBOM.cdx.json"
    write_json(sbom_path, make_bom(plan, binaries, identity_path))
    payload.update({"BUILD-IDENTITY.json": identity_path, "SBOM.cdx.json": sbom_path})
    archive = output / ("check.zip" if args.check else profile["portableArchive"])
    with zipfile.ZipFile(archive, "x") as bundle:
        for name, path in sorted(payload.items()):
            entry = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            bundle.writestr(entry, path.read_bytes(), compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(archive) as bundle:
        if bundle.namelist() != sorted(payload) or bundle.testzip():
            raise ValueError("ZIP inventory mismatch")
        for name, path in payload.items():
            digest = hashlib.sha256(bundle.read(name)).hexdigest().upper()
            if digest != sha(path) or (name in binaries and digest != binaries[name]["sha256"]):
                raise ValueError(f"ZIP binding mismatch: {name}")
    print(len(payload), "verified Portable entries", sha(archive))
    if not args.check:
        source = output / profile["sourceArchive"].format(commit12=commit[:12])
        write_source(source, commit)
        print("Source ZIP", sha(source))


if __name__ == "__main__":
    main()
