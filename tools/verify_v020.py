# Copyright (c) 2026 guardiancrow. MIT.
"""Bind the v0.2.0 product manifest to the approved Phase 5 installation."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LEDGER = ROOT / "cmake/security/sec-maint-v013/5/source-inputs-v1.json"
LEDGER_HASH = "386b5bd92f321a5a31c620b76c617a62a7c61b3d20715381bdb899f525400600"


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest().upper()


def read(path):
    return json.loads(path.read_bytes())


def verify(run):
    run = run.resolve(strict=True)
    if run.parent != ROOT / "build/release-v020" or sha(LEDGER).lower() != LEDGER_HASH:
        raise ValueError("Unexpected release run or Phase 5 ledger")
    plan = read(LEDGER)
    manifest = ROOT / "vcpkg.json"
    data = manifest.read_bytes()
    old = data.replace(b'"version-string": "0.2.0"', b'"version-string": "0.1.3"', 1)
    bindings = {row["path"]: row["sha256"] for row in plan["files"]}
    if old == data or hashlib.sha256(old).hexdigest().upper() != bindings["vcpkg.json"]:
        raise ValueError("Only the product metadata may differ from Phase 5")
    for path, expected in bindings.items():
        if (path.startswith(("vcpkg-overlays/", "triplets/", "cmake/"))
                and path != "cmake/security/sec-maint-v013/ShippingPrivacy.cmake"
                or path == "vcpkg-configuration.json"):
            if sha(ROOT / path) != expected:
                raise ValueError(f"Dependency input changed: {path}")
    tools = read(LEDGER.parents[1] / "toolchain-v1.json")
    installed = run / "installed"
    receipt = installed / "share/clipss2-sec-maint-5-install-receipt-v1.json"
    marker = installed / "share/clipss2-sec-maint-5-installed-v1.json"
    info = read(receipt)
    seal = read(marker)
    if (info["receiptId"] != receipt.stem or seal["markerId"] != marker.stem
            or seal["receiptSha256"].upper() != sha(receipt)
            or info["sourceInputsSha256"] != LEDGER_HASH or seal["sourceInputsSha256"] != LEDGER_HASH
            or info["vcpkgBaseline"] != plan["builtinBaseline"]
            or info["vcpkgToolSha256"] != tools["vcpkgToolSha256"]
            or sha(run / "vcpkg/vcpkg.exe") != tools["vcpkgToolSha256"]):
        raise ValueError("Unapproved Phase 5 installation")
    files = {row["path"]: row for row in info["inventory"]}
    actual = {p.relative_to(installed).as_posix() for p in installed.rglob("*")
              if p.is_file() and p not in (receipt, marker)}
    if files.keys() != actual:
        raise ValueError("Installed inventory mismatch")
    for name, row in files.items():
        path = installed / name
        if path.stat().st_size != row["size"] or sha(path) != row["sha256"].upper():
            raise ValueError(f"Installed file mismatch: {name}")
    status = (installed / "vcpkg/status").read_text(encoding="utf-8")
    rows = []
    for block in status.strip().split("\n\n"):
        fields = dict(line.split(": ", 1) for line in block.splitlines() if ": " in line)
        if fields["Status"] != "install ok installed":
            raise ValueError("Incomplete installation")
        rows.append(dict(name=fields["Package"], version=fields.get("Version"),
                         portVersion=int(fields.get("Port-Version", 0)), feature=fields.get("Feature"),
                         triplet=fields["Architecture"], depends=fields.get("Depends"), abi=fields.get("Abi")))
    sealed = [{k: v for k, v in row.items() if k != "priorAbi"} for row in info["packages"]]
    if rows != sealed or rows != plan["releasePackageStatus"]:
        raise ValueError("Phase 5 package, feature or ABI mismatch")
    binding = dict(scope="release-v020", version="0.2.0", manifestSha256=sha(manifest),
                sourceInputsSha256=sha(LEDGER), installedReceiptSha256=sha(receipt),
                installedMarkerSha256=sha(marker))
    if (ROOT / ".git").exists():
        git = ["git", "--no-optional-locks", "-C", str(ROOT)]
        if not subprocess.check_output([*git, "status", "--porcelain"]):
            binding["sourceCommit"] = subprocess.check_output([*git, "rev-parse", "HEAD"]).decode().strip()
            binding["sourceTree"] = subprocess.check_output([*git, "rev-parse", "HEAD^{tree}"]).decode().strip()
    return binding


if __name__ == "__main__":
    location = Path(sys.argv[1])
    result = verify(location)
    record = location / "dependency-binding.json"
    if record.exists() and read(record) != result:
        raise ValueError("Use a fresh run for different product or dependency inputs")
    if sys.argv[2:] == ["--linked"]:
        result["exeSha256"] = sha(location / "build/clipss2.exe")
        record = location / "linked-product.json"
    record.write_text(
        json.dumps(result, indent=2) + "\n", encoding="utf-8", newline="\n")
