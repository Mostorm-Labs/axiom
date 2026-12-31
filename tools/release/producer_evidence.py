"""Fail-closed validation of producer jobs from a trusted Actions API response.

This policy verifies the required
steps ran in the same attempt; artifact bytes and product signatures still need
independent validation before publication.
"""
import re


ORDER = {
    "sdk / Build and verify web": ("Verify hosted source and admission (shadow)",
                                   "Web SDK, browser, package and consumer tests",
                                   "Check removal on this hosted producer even on cancellation"),
    "sdk / Build and verify windows": (
        "Verify CI-01 source and admission (shadow)",
        "Check tools, active console, dedicated UI identity and signing certificate",
        "Locked SDK and Windows tests", "Verify unsigned desktop",
        "Recheck same-run regression before product signing", "Sign only the accepted desktop batch",
        "Verify timestamped archives and signed desktop consumers", "Remove CI-01 working files"),
    "sdk / native-sdk / native (apple)": (
        "Check native capacity, tree and interpreter before staging", "Verify Apple source and admission (shadow)",
        "Bind automatic Apple producer identity", "Compile unsigned native SDKs",
        "Require same-run regression before native staging", "Recheck Apple source after regression",
        "Build native SDKs and verify native payloads",
        "Run RELEASE semantic checks on macOS", "GT-G0-13 Apple host/reference (iPhone + iPadOS)",
        "Check removal on this hosted producer even on cancellation"),
}
REQUIRED = {name: set(steps) for name, steps in ORDER.items()}


FIXED_RUNNERS = {
    "sdk / Build and verify windows": (464, "windows-ci-01", "windows-build-signing"),
    "sdk / native-sdk / native (apple)": (666, "mac-ci-arm64-03-Gin", "Default"),
}


def validate(*, run_id, revision, attempt, total_count, jobs):
    try:
        if (type(run_id) is not int or run_id < 1 or type(attempt) is not int or attempt < 1
                or not isinstance(revision, str) or not re.fullmatch("[0-9a-f]{40}", revision)
                or type(total_count) is not int or not isinstance(jobs, list) or total_count != len(jobs)):
            raise ValueError("Incomplete job response")
        ids = [job["id"] for job in jobs]
        if any(type(job_id) is not int or job_id < 1 for job_id in ids) or len(set(ids)) != len(ids):
            raise ValueError("Duplicate job identity")
        for name, required_steps in REQUIRED.items():
            matching = [job for job in jobs if job["name"] == name]
            if len(matching) != 1:
                raise ValueError("Missing or ambiguous producer")
            job = matching[0]
            if (type(job["run_id"]) is not int or job["run_id"] != run_id
                    or type(job["run_attempt"]) is not int or job["run_attempt"] != attempt or job["head_sha"] != revision
                    or job["status"] != "completed" or job["conclusion"] != "success"
                    or type(job["runner_id"]) is not int or job["runner_id"] < 1):
                raise ValueError("Untrusted producer identity or result")
            if name in FIXED_RUNNERS:
                runner_id, runner_name, group = FIXED_RUNNERS[name]
                group_ok = (type(job.get('runner_group_id')) is int and job.get('runner_group_id') == 1 and job.get('runner_group_name') in ('default', 'Default')
                            and {'self-hosted', 'macOS', 'ARM64', 'mac-ci-arm64-03'} <= set(job['labels'])) if runner_id == 666 else job.get('runner_group_name') == group
                if (job['runner_id'], job['runner_name']) != (runner_id, runner_name) or not group_ok:
                    raise ValueError("Unexpected producer runner")
            steps = job["steps"]
            numbers = {}
            for step_name in required_steps:
                matches = [step for step in steps if step["name"] == step_name]
                if (len(matches) != 1 or matches[0]["status"] != "completed"
                        or matches[0]["conclusion"] != "success"
                        or type(matches[0]["number"]) is not int or matches[0]["number"] < 1):
                    raise ValueError("Missing or unsuccessful producer step")
                numbers[step_name] = matches[0]["number"]
            ordered = [numbers[step_name] for step_name in ORDER[name]]
            if ordered != sorted(set(ordered)):
                raise ValueError("Producer steps are out of order")
        return True
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError("Malformed producer evidence") from error
