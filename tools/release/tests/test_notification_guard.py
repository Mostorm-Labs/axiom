import copy
import tempfile
from pathlib import Path
import unittest

from tools.release import notification_guard
from tools.release.tests.test_release_recovery_e2e import InMemoryGitHub


class NotificationGuardTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.world = InMemoryGitHub(Path(temp.name))
        self.history, self.sends = [], 0

    def invoke(self, **changes):
        def send():
            self.sends += 1
        args = dict(identity=self.world.identity, facts=self.world.facts, manifest_digest='a'*64,
                    release_id=10, verify_published=lambda *_:True,
                    claims=lambda _:list(self.history), claim=lambda _:self.history.append('pending'),
                    send=send, complete=lambda _:self.history.append('success'))
        return notification_guard.send_once(**(args | changes))

    def test_single_send_and_repeat_readback(self):
        self.assertEqual(self.invoke(), 'sent')
        self.assertEqual(self.invoke(), 'already-sent')
        self.assertEqual(self.sends, 1)

    def test_lost_webhook_ack_is_never_resent(self):
        def lost():
            self.sends += 1
            raise TimeoutError('synthetic lost acknowledgement')
        with self.assertRaises(TimeoutError):
            self.invoke(send=lost)
        self.assertEqual(self.invoke(), 'delivery-unknown')
        self.assertEqual(self.sends, 1)

    def test_explicit_rejection_is_retryable_but_lost_response_is_unknown(self):
        from tools.release import wecom_release
        def rejected():
            self.sends += 1
            raise wecom_release.WeComRejected('synthetic rejection')
        with self.assertRaises(wecom_release.WeComRejected):
            self.invoke(send=rejected, reject=lambda _:self.history.append('failure'))
        self.assertEqual(self.history,['pending','failure'])
        self.assertEqual(self.invoke(),'sent')
        self.assertEqual(self.sends,2)
        self.history.clear()
        def unknown(): raise TimeoutError('lost response')
        with self.assertRaises(TimeoutError):
            self.invoke(send=unknown, reject=lambda _:self.history.append('failure'))
        self.assertEqual(self.history,['pending'])
        self.assertEqual(self.invoke(),'delivery-unknown')

    def test_bad_evidence_or_ambiguous_claim_never_sends(self):
        facts = copy.deepcopy(self.world.facts)
        facts['regression']['attempt'] = 2
        for changes in ({'facts':facts}, {'verify_published':lambda *_:False}, {'release_id':True},
                        {'claims':lambda _:['pending','pending']}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                self.invoke(**changes)
        self.assertEqual(self.sends, 0)

    def test_pending_observation_requires_exact_evidence_and_never_sends(self):
        self.history.append('pending')
        args = dict(identity=self.world.identity, facts=self.world.facts, manifest_digest='a'*64,
                    release_id=10, verify_published=lambda *_:True, claims=lambda _:list(self.history),
                    record=lambda _, value:self.history.append(value))
        with self.assertRaises(ValueError):
            notification_guard.reconcile(**(args | {'verify_published':lambda *_:False}), decision='delivered')
        self.assertEqual(self.history, ['pending'])
        self.assertEqual(notification_guard.reconcile(**args, decision='delivered'), 'delivered')
        self.assertEqual(self.invoke(), 'already-sent')
        self.assertEqual(self.sends, 0)
        with self.assertRaises(ValueError): notification_guard.reconcile(**args, decision='not-delivered')

    def test_confirmed_not_delivered_allows_one_independent_retry(self):
        self.history.append('pending')
        args = dict(identity=self.world.identity, facts=self.world.facts, manifest_digest='a'*64,
                    release_id=10, verify_published=lambda *_:True, claims=lambda _:list(self.history),
                    record=lambda _, value:self.history.append(value))
        self.assertEqual(notification_guard.reconcile(**args, decision='not-delivered'), 'not-delivered')
        self.assertEqual(self.invoke(), 'sent')
        self.assertEqual(self.invoke(), 'already-sent')
        self.assertEqual((self.history, self.sends), (['pending','failure','pending','success'], 1))
        for invalid in (['failure'], ['pending','success','pending'], ['pending','failure','failure']):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                notification_guard.state(invalid)
