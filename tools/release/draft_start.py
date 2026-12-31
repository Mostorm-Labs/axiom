"""Establish an immutable-batch draft after authenticated release evidence.

The caller must derive facts from the live same-run workflow and pass a token
that can list draft releases. The write callback is deliberately narrow and
is not connected to the production workflow.
"""
from tools.release import candidate_refs
from tools.release import batch_manifest, parallel_policy, recovery_state, upload_resume


def preflight(*, identity, facts, digests, expected, api, artifact_bytes, asset_bytes):
    """Read all drafts before registry writes; reject a foreign or damaged release."""
    if not parallel_policy.ready('publish', identity, facts):
        raise ValueError('Unverified release run')
    recovery_state.tag_ref(identity, api)
    tag = candidate_refs.release_tag(identity)
    matches = [item for item in recovery_state.items(api, 'releases') if item['tag_name'] == tag]
    if len(matches) > 1:
        raise ValueError('Ambiguous release')
    if not matches:
        return None
    state = recovery_state.collect(identity=identity, facts=facts, digests=digests, expected=expected,
                                   api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes)
    upload_resume.plan(identity=identity, facts=facts, digests=state['digests'], expected=set(state['digests']),
                       release=state['release'], assets=state['assets'], tag_sha=state['tag_sha'])
    return state


def establish(*, identity, facts, digests, expected, api, artifact_bytes, asset_bytes, create):
    try:
        if not parallel_policy.ready('publish', identity, facts):
            raise ValueError('Unverified release run')
        data = batch_manifest.contents(identity, digests, expected)
        recovery_state.authenticate_manifest(identity, digests, expected, api, artifact_bytes, data)
        before = recovery_state.tag_ref(identity, api)
        tag = candidate_refs.release_tag(identity)
        releases = recovery_state.items(api, 'releases')
        matches = [item for item in releases if item['tag_name'] == tag]
        if len(matches) > 1:
            raise ValueError('Ambiguous release')
        if not matches:
            if recovery_state.tag_ref(identity, api) != before:
                raise ValueError('Tag changed before draft creation')
            error = None
            try:
                create(identity, data)
            except Exception as failure:
                # Do not repeat an ambiguous POST. Only matching readback can
                # prove that the original request created the expected draft.
                error = failure
            try:
                state = recovery_state.collect(identity=identity, facts=facts, digests=digests, expected=expected,
                                               api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes)
            except Exception:
                if error is not None:
                    raise error
                raise
            return state
        return recovery_state.collect(identity=identity, facts=facts, digests=digests, expected=expected,
                                      api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes)
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Incomplete draft admission evidence') from error
