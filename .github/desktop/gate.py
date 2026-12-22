def check_tests(xml, expected):
    cases = xml.findall('.//testcase')
    if len(cases) != len(expected) or {case.get('name') for case in cases} != expected:
        raise ValueError('CTest missing, unexpected or duplicate cases')
    for case in cases:
        if case.get('status') not in (None, 'run', 'passed') or any(case.find(t) is not None for t in ('skipped','failure','error')):
            raise ValueError('Incomplete case: ' + case.get('name'))


def verify_receipt(request, receipt):
    expected = dict(**request, session=1, installed=request['dll'], unpacked=request['dll'],
                    status='PASS', gui='SDKWindowsPublicAdapter', build='2.3.0.0')
    if receipt != expected or type(receipt['session']) is not int:
        raise ValueError('Desktop response is incomplete or belongs to another build')
