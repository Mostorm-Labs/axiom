import unittest
from tools.release import candidate_binding as b, candidate_state as s


class CandidateState(unittest.TestCase):
    def test_retry_requires_failed_previous_and_next_ordinal(self):
        one, changed = s.next_candidate(None,'v2.12.7-rc.1','a'*40)
        self.assertTrue(changed)
        for tag, sha, failed in [('v2.12.7-rc.2','a'*40,False),('v2.12.7-rc.2','b'*40,False),
                                  ('v2.12.7-rc.3','b'*40,True),('web-v2.12.7-rc.2','b'*40,True)]:
            with self.subTest(tag=tag,sha=sha,failed=failed), self.assertRaises(ValueError):
                s.next_candidate(one,tag,sha,prior_failed=failed)
        same, changed = s.next_candidate(one,'v2.12.7-rc.2',one.sha,prior_failed=True)
        self.assertTrue(changed)
        self.assertEqual(same.sha,one.sha)
        self.assertEqual(same.candidate,'v2.12.7-rc.2')
        two, changed = s.next_candidate(one,'v2.12.7-rc.2','b'*40,prior_failed=True)
        self.assertTrue(changed)
        self.assertEqual(s.next_candidate(two,'v2.12.7-rc.2','b'*40),(two,False))

    def test_promote_exact_batch_once_and_refuse_other_scope(self):
        one, _ = s.next_candidate(None,'web-v2.12.7-rc.1','a'*40)
        binding = b.Binding('web-v2.12.7-rc.1','web','2.12.7','a'*40,101,1,258,'b'*64)
        done, changed = s.promote(one,binding)
        self.assertTrue(changed)
        self.assertEqual(s.promote(done,binding),(done,False))
        with self.assertRaises(ValueError): s.next_candidate(done,'web-v2.12.7-rc.2','c'*40,prior_failed=True)
        wrong = b.Binding('v2.12.7-rc.1','full','2.12.7','a'*40,101,1,258,'b'*64)
        with self.assertRaises(ValueError): s.promote(one,wrong)
        wrong_batch = b.Binding('web-v2.12.7-rc.1','web','2.12.7','a'*40,102,1,258,'b'*64)
        with self.assertRaises(ValueError): s.promote(done,wrong_batch)


if __name__ == '__main__': unittest.main()
