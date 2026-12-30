"""Verify same-run artifact identities and bytes without extracting archives.

The trusted caller must obtain the artifact metadata and producer receipts from
GitHub for the exact run and attempt. This is an integrity check, not a product
signature verifier, publication decision, or substitute for platform tests.
"""
import hashlib
import re

REPOSITORY_ID = 1306396623
SHA = re.compile(r"[0-9a-f]{40}")
DIGEST = re.compile(r"sha256:[0-9a-f]{64}")


def verify(*, run_id, attempt, revision, version, expected, artifacts, receipts, read):
    try:
        if (type(run_id) is not int or run_id < 1 or type(attempt) is not int or attempt != 1
                or not isinstance(revision, str) or not SHA.fullmatch(revision)
                or not isinstance(version, str) or not re.fullmatch(r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}", version)
                or not isinstance(expected, set) or not expected
                or any(not isinstance(n, str) or not n for n in expected)):
            raise ValueError("Invalid release identity")
        if (not isinstance(artifacts, list) or not isinstance(receipts, list)
                or len(artifacts) != len(expected) or len(receipts) != len(expected)):
            raise ValueError("Incomplete artifact inventory")
        by_name = {item["name"]: item for item in artifacts}
        proofs = {item["name"]: item for item in receipts}
        if set(by_name) != expected or set(proofs) != expected:
            raise ValueError("Unexpected or duplicate artifact")
        ids = set()
        for name in sorted(expected):
            item, proof = by_name[name], proofs[name]
            artifact_id = item["id"]
            source = item["workflow_run"]
            digest = item["digest"]
            if (type(artifact_id) is not int or artifact_id < 1 or artifact_id in ids
                    or item["expired"] is not False or not isinstance(digest, str) or not DIGEST.fullmatch(digest)
                    or source["id"] != run_id or source["head_sha"] != revision
                    or source["repository_id"] != REPOSITORY_ID or source["head_repository_id"] != REPOSITORY_ID
                    or proof != {"name": name, "artifact_id": artifact_id, "run_id": run_id,
                                 "attempt": attempt, "revision": revision, "version": version, "digest": digest}):
                raise ValueError("Artifact provenance mismatch")
            ids.add(artifact_id)
            contents = read(artifact_id)
            if not isinstance(contents, bytes) or "sha256:" + hashlib.sha256(contents).hexdigest() != digest:
                raise ValueError("Artifact digest mismatch")
        return {name: by_name[name]["digest"] for name in sorted(expected)}
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError("Missing artifact evidence") from error
