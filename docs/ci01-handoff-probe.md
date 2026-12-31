# CI-01 handoff directory probe

This optional, manual-only diagnostic classifies the temporary-directory
failure observed during Build 256. It does not build, sign, publish, use
release credentials, fetch product artifacts, or change existing ACLs. The
workflow serializes with `axiom-ci01`, targets only runner 464, and has a
12-minute timeout. Normal execution is expected to take under three minutes;
an unavailable machine-wide Python 3.12.10 fails without running the probe.

After the change is reviewed and merged, a separately authorized maintainer may
dispatch it only on protected current `main` with `reviewed_sha` set to the
full, reviewed current main SHA. Obtain the owner's approval before dispatch.
The workflow independently rechecks main, the immutable `v2.12.5` tag and
runner assignment before running. The only input is the reviewed SHA. It reads
the fixed original directory script from the tagged source and passes it to a
credential-free Python process. It creates only two unique per-run temporary
directories, tests initial and existing-directory calls, then removes only
paths it can prove are its own and verifies removal. An unsafe or unverified
path is left untouched and reported as `cleanup: unconfirmed`; the machine
operator must investigate rather than blindly delete it.

The result contains only fixed categories for parent safety, child safety,
subprocess and cleanup outcomes. It never emits paths, identities, ACL entries,
environment values or raw process errors. Its temporary files are synthetic and
not release evidence. Remove the diagnostic after the incident by reverting
the reviewed change through a normal PR; removal does not affect SDK products.
