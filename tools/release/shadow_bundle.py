"""Exercise candidate checks end to end without publication or credentials.

This staged path is not a release authorization. In particular, platform
signature verification, confidential transfer and publishing are not supplied.
"""
import hashlib
import io
from pathlib import Path
import stat
import tempfile
import zipfile

from tools.release import artifact_inventory, package_inventory, producer_evidence, tag_snapshot


def verify(*, event, api, registry_check, jobs, total_jobs, artifacts, receipts, read):
    admission = tag_snapshot.collect(event=event, api=api, registry_check=registry_check)
    producer_evidence.validate(run_id=event["run_id"], revision=admission["sha"], attempt=event["attempt"],
                               total_count=total_jobs, jobs=jobs)
    captured = {}

    def capture(artifact_id):
        if artifact_id in captured:
            raise ValueError("Duplicate artifact read")
        captured[artifact_id] = read(artifact_id)
        return captured[artifact_id]

    artifact_inventory.verify(run_id=event["run_id"], attempt=event["attempt"], revision=admission["sha"],
                              version=admission["version"], expected=package_inventory.EXPECTED,
                              artifacts=artifacts, receipts=receipts, read=capture)
    package_digests = {}
    with tempfile.TemporaryDirectory(prefix="axiom-shadow-") as directory:
        root = Path(directory)
        for item in artifacts:
            name = item["name"]
            with zipfile.ZipFile(io.BytesIO(captured[item["id"]])) as archive:
                entries = archive.infolist()
                if (len(entries) != 1 or entries[0].filename != name or entries[0].is_dir()
                        or stat.S_ISLNK(entries[0].external_attr >> 16) or entries[0].file_size > 2 * 1024**3):
                    raise ValueError("Unexpected artifact archive")
                digest = hashlib.sha256()
                with archive.open(entries[0]) as source, (root / name).open("xb") as output:
                    while chunk := source.read(1024 * 1024):
                        digest.update(chunk)
                        output.write(chunk)
                package_digests[name] = digest.hexdigest()
        package_inventory.verify(root, package_digests, admission["sha"], admission["version"], event["run_number"])
    return {"revision": admission["sha"], "version": admission["version"], "run": event["run_id"],
            "build": event["run_number"], "publish_authorized": False}
