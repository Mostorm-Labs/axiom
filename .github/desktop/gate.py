def check_tests(xml, expected):
    cases = xml.findall('.//testcase')
    if len(cases) != len(expected) or {case.get('name') for case in cases} != expected:
        raise ValueError('CTest missing, unexpected or duplicate cases')
    for case in cases:
        if case.get('status') not in (None, 'run', 'passed') or any(case.find(t) is not None for t in ('skipped','failure','error')):
            raise ValueError('Incomplete case: ' + case.get('name'))


def verify_receipt(request, receipt):
    expected = dict(**request, session=1, installed=request['dll'], unpacked=request['dll'],
                    status='PASS', gui='SDKWindowsPublicAdapter')
    if receipt != expected or type(receipt['session']) is not int:
        raise ValueError('Desktop response is incomplete or belongs to another build')


def check_demo(lines, request):
    import json
    builds = [json.loads(line[6:]) for line in lines if line.startswith('BUILD ')]
    if (len(builds) != 1 or builds[0].get('sdkVersion') != request['build']
            or builds[0].get('sourceRevision') != request['revision'] or builds[0].get('dirty') is not False
            or lines.count('PASS DLL /MD external app, real HWND input, commands, isolated owners, lifecycle') != 1):
        raise ValueError('Missing real window result or mismatched Demo build')
