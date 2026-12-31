import json
import unittest
from tools.release import candidate_binding as c


class CandidateBinding(unittest.TestCase):
    def setUp(self):
        self.value = c.Binding('v2.12.7-rc.4', 'full', '2.12.7', 'a'*40, 12345, 2, 258, 'b'*64)
        self.ref = {'name': self.value.candidate, 'type': 'tag', 'sha': self.value.sha}
        self.formal = {'name': 'v2.12.7', 'type': 'tag', 'sha': self.value.sha}
        self.run = dict(id=12345, attempt=2, number=258, head_sha='a'*40,
                        head_branch='v2.12.7-rc.4', status='completed', conclusion='success')
        self.manifest = dict(manifest_sha256='b'*64, run=12345, attempt=2, build=258, sha='a'*40)

    def check(self, **change):
        args = dict(candidate_ref=self.ref, formal_ref=self.formal, source_version='2.12.7',
                    run=self.run, artifacts=self.manifest, candidate_names=['v2.12.7-rc.3','v2.12.7-rc.4'])
        args.update(change)
        return c.verify_snapshot(self.value, **args)

    def test_canonical_round_trip_and_distinct_numbers(self):
        self.assertEqual(c.parse_annotation(self.value.annotation()), self.value)
        self.assertTrue(self.check())
        self.assertNotEqual(c.parse_candidate(self.value.candidate)[2], self.value.build)
        self.assertNotEqual(self.value.run, self.value.build)
        self.assertNotEqual(self.value.attempt, self.value.run)

    def test_preflight_does_not_require_formal_tag(self):
        self.assertTrue(c.verify_preflight(self.value, candidate_ref=self.ref, source_version='2.12.7',
                                          run=self.run, artifacts=self.manifest,
                                          candidate_names=['v2.12.7-rc.4']))
        with self.assertRaises(ValueError): self.check(formal_ref=None)

    def test_strict_tags_and_annotations(self):
        for tag in ('v2.12.7', 'v2.12.7-rc.0', 'v2.12.7-rc.01', 'v02.12.7-rc.1', 'v2.12.7-rc.1x', 'v2.12.7-rc.1\n'):
            with self.subTest(tag=tag), self.assertRaises(ValueError): c.parse_candidate(tag)
        for value in ('{}', self.value.annotation()+' ', self.value.annotation().replace('"schema":1', '"schema":true'),
                      self.value.annotation().replace('"schema":1', '"schema":1,"schema":1')):
            with self.subTest(value=value), self.assertRaises(ValueError): c.parse_annotation(value)

    def test_wrong_batch_and_failed_or_skipped_rejected(self):
        for field, value in [('id',12346),('attempt',1),('number',259),('head_sha','c'*40),
                             ('head_branch','v2.12.7-rc.3'),('status','in_progress'),('conclusion','failure')]:
            with self.subTest(field=field), self.assertRaises(ValueError): self.check(run=self.run | {field:value})
        for field, value in [('run',12346),('attempt',1),('build',259),('sha','c'*40),('manifest_sha256','d'*64)]:
            with self.subTest(field=field), self.assertRaises(ValueError): self.check(artifacts=self.manifest | {field:value})

    def test_old_competing_and_wrong_ref_rejected(self):
        for names in (['v2.12.7-rc.3','v2.12.7-rc.4','v2.12.7-rc.5'], ['v2.12.7-rc.4','v2.12.7-rc.4'],
                      ['v2.12.8-rc.1'], ['v2.12.7-rc.4','web-v2.12.7-rc.1'], []):
            with self.subTest(names=names), self.assertRaises(ValueError): self.check(candidate_names=names)
        for key, val in [('candidate_ref', self.ref | {'sha':'c'*40}), ('formal_ref', self.formal | {'type':'commit'}),
                         ('source_version','2.12.8')]:
            with self.subTest(key=key), self.assertRaises(ValueError): self.check(**{key:val})

    def test_web_scope_has_distinct_tags_and_shared_version(self):
        web = c.Binding('web-v2.12.7-rc.4','web','2.12.7','a'*40,12345,2,258,'b'*64)
        run = self.run | {'head_branch':web.candidate}
        formal = self.formal | {'name':'web-v2.12.7'}
        self.assertTrue(c.verify_snapshot(web,candidate_ref=self.ref | {'name':web.candidate},formal_ref=formal,
                                         source_version='2.12.7',run=run,artifacts=self.manifest,
                                         candidate_names=[web.candidate]))
        with self.assertRaises(ValueError):
            c.verify_snapshot(web,candidate_ref=self.ref | {'name':web.candidate},formal_ref=self.formal,
                              source_version='2.12.7',run=run,artifacts=self.manifest,candidate_names=[web.candidate])
        with self.assertRaises(ValueError):
            c.verify_preflight(web,candidate_ref=self.ref | {'name':web.candidate},source_version='2.12.7',
                               run=run,artifacts=self.manifest,candidate_names=[web.candidate,self.value.candidate])

    def test_failed_candidate_retries_new_source_without_version_bump(self):
        newer = c.Binding('v2.12.7-rc.5','full','2.12.7','c'*40,12346,1,301,'d'*64)
        with self.assertRaises(ValueError):
            self.check(candidate_names=[self.value.candidate,newer.candidate])
        self.assertTrue(c.verify_preflight(newer,
            candidate_ref={'name':newer.candidate,'type':'tag','sha':newer.sha}, source_version='2.12.7',
            run={'id':12346,'attempt':1,'number':301,'head_sha':'c'*40,'head_branch':newer.candidate,
                 'status':'completed','conclusion':'success'},
            artifacts={'manifest_sha256':'d'*64,'run':12346,'attempt':1,'build':301,'sha':'c'*40},
            candidate_names=[self.value.candidate,newer.candidate]))
        with self.assertRaises(ValueError):
            c.Binding('v2.12.7-rc.5','full','2.12.7','c'*40,12346,1,9007199254740992,'d'*64)

    def test_no_guessed_selection_when_same_sha_has_many_candidates(self):
        self.assertEqual(c.parse_annotation(self.value.annotation()).candidate, 'v2.12.7-rc.4')
        self.assertTrue(self.check())
        with self.assertRaises(ValueError): self.check(candidate_names=['v2.12.7-rc.4','v2.12.7-rc.5'])


if __name__ == '__main__':
    unittest.main()
