"""Fail-closed validation of producer jobs from a trusted Actions API response.

This prospective policy is not wired to publication. It verifies the required
steps ran in the same attempt; artifact bytes and product signatures still need
independent validation before publication.
"""
import re


REQUIRED = {
    "sdk / Build and verify web": {"Build, test and package"},
    "sdk / Build and verify windows": {"Locked SDK and Windows tests", "Sign only the accepted desktop batch",
                                       "Verify timestamped archives and signed desktop consumers"},
    "sdk / native-sdk / native (apple)": {"Build native SDKs and verify native payloads",
                                          "Run RELEASE semantic checks on macOS",
                                          "GT-G0-13 Apple host/reference (iPhone + iPadOS)"},
}


def validate(*, run_id, revision, attempt, total_count, jobs):
    try:
        if (type(run_id) is not int or run_id < 1 or attempt != 1 or type(attempt) is not int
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
            steps = job["steps"]
            for step_name in required_steps:
                matches = [step for step in steps if step["name"] == step_name]
                if (len(matches) != 1 or matches[0]["status"] != "completed"
                        or matches[0]["conclusion"] != "success"):
                    raise ValueError("Missing or unsuccessful producer step")
        return True
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError("Malformed producer evidence") from error
