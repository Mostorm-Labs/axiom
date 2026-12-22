import unittest
from gate import check_tests, verify_receipt
from xml.etree import ElementTree as ET

class Gate(unittest.TestCase):
    def test_requires_actual_pass(self):
        ok = '<testcase name="A" status="run"/>'
        check_tests(ET.fromstring('<testsuite>'+ok+'</testsuite>'), {'A'})
        for items in ['',ok+ok,'<testcase name="B"/>','<testcase name="A" status="notrun"/>',
                      *['<testcase name="A"><'+x+'/></testcase>' for x in ('skipped','failure','error')]]:
            with self.subTest(items=items),self.assertRaises(ValueError):
                check_tests(ET.fromstring('<testsuite>'+items+'</testsuite>'),{'A'})

    def test_requires_matched_request_and_both_consumers(self):
        req=dict(build='3.2.1.145',parent='21',run='99',revision='a'*40,dll='b'*64,adapter='c'*64,workflow='d'*40,attempt='1')
        result=dict(**req,session=1,installed=req['dll'],unpacked=req['dll'],status='PASS',gui='SDKWindowsPublicAdapter')
        verify_receipt(req,result)
        for key in result:
            with self.subTest(key=key),self.assertRaises(ValueError):
                verify_receipt(req,{**result,key:0})
if __name__=='__main__':
    unittest.main()
