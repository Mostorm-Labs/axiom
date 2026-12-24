#!/usr/bin/env python3
"""Small independent mock to exercise clients before A/B/C are integrated."""
import json
import sys

scene, revision = None, 0
for line in sys.stdin:
    req = json.loads(line)
    if 'id' not in req:
        continue
    method, params = req['method'], req.get('params', {})
    if method == 'initialize':
        result = {'protocolVersion':'2025-03-26','capabilities':{'tools':{}},
                  'serverInfo':{'name':'mock','version':'1'}}
    elif method == 'tools/list':
        result = {'tools':[{'name':n,'inputSchema':{'type':'object'}} for n in ('new_board','query_draft','patch_board')]}
    elif method == 'tools/call':
        name, a = params['name'], params.get('arguments', {})
        err = None
        if name == 'new_board':
            scene, revision = {'version':1,'objects':[]}, revision+1
            value = {'scene':scene,'revision':str(revision)}
        elif name == 'query_draft' and scene is not None:
            value = {'scene':scene,'revision':str(revision)}
        elif name == 'patch_board' and scene is not None:
            if a['revision'] != str(revision): err = 'STALE'
            else:
                candidate = json.loads(json.dumps(scene)); results = []
                for c in a['changes']:
                    obj = c.get('after') if c['action'] == 'add' else c.get('before')
                    if c['action'] == 'update' and c['after']['id'] != obj['id']:
                        err = 'INVALID_PATCH'; break
                    idx = next((i for i,v in enumerate(candidate['objects']) if v['id'] == obj['id']), None)
                    if c['action'] == 'add' and idx is None:
                        candidate['objects'].append(obj); status = 'applied'
                    elif c['action'] == 'add' and candidate['objects'][idx] == obj: status = 'alreadyApplied'
                    elif c['action'] == 'update' and idx is not None and candidate['objects'][idx] == obj:
                        candidate['objects'][idx] = c['after']; status = 'applied'
                    else: err = 'CONFLICT'; break
                    results.append({'id':obj['id'],'status':status})
                if not err:
                    if any(r['status'] == 'applied' for r in results): scene, revision = candidate, revision+1
                    value = {'revision':str(revision),'results':results}
        else: err = 'UNKNOWN_TOOL'
        result = {'content':[{'type':'text','text':err if err else json.dumps(value)}]}
        if err: result['isError'] = True
    else:
        print(json.dumps({'jsonrpc':'2.0','id':req['id'],'error':{'code':-32601,'message':'Method not found'}}),flush=True)
        continue
    print(json.dumps({'jsonrpc':'2.0','id':req['id'],'result':result}),flush=True)
