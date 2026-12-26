"""网络响应健壮性：异常结构不应导致原生层崩溃。"""
import json

def parse_models(body):
    try:
        j = json.loads(body)
    except Exception:
        return None
    if not isinstance(j, dict) or 'data' not in j or not isinstance(j['data'], list):
        return []
    out = []
    for m in j['data']:
        if isinstance(m, dict) and isinstance(m.get('id'), str):
            out.append(m['id'])
    return out

def parse_balance(body):
    try:
        j = json.loads(body)
    except Exception:
        return None
    if not isinstance(j, dict) or 'balance_infos' not in j or not isinstance(j['balance_infos'], list):
        return 0.0
    for b in j['balance_infos']:
        if not isinstance(b, dict):
            continue
        if b.get('currency') != 'CNY':
            continue
        raw = b.get('total_balance')
        if raw is None:
            continue
        try:
            return float(raw)
        except Exception:
            return 0.0
    return 0.0

CASES = [
    ('正常模型列表', parse_models('{"data":[{"id":"a"},{"id":"b"}]}'), ['a', 'b']),
    ('模型列表缺 data', parse_models('{"error":"x"}'), []),
    ('模型 data 非数组', parse_models('{"data":{}}'), []),
    ('模型项缺 id', parse_models('{"data":[{"name":"x"},{"id":"c"}]}'), ['c']),
    ('余额正常', parse_balance('{"balance_infos":[{"currency":"CNY","total_balance":"12.34"}]}'), 12.34),
    ('余额缺字段', parse_balance('{"foo":1}'), 0.0),
    ('余额非 CNY', parse_balance('{"balance_infos":[{"currency":"USD","total_balance":"9"}]}'), 0.0),
    ('余额数字型', parse_balance('{"balance_infos":[{"currency":"CNY","total_balance":5}]}'), 5.0),
    ('余额非法值', parse_balance('{"balance_infos":[{"currency":"CNY","total_balance":"abc"}]}'), 0.0),
    ('HTML 错误页', parse_models('<html>502</html>'), None),
]

fail = 0
for name, got, want in CASES:
    ok = got == want
    print(('PASS' if ok else 'FAIL'), name, '' if ok else f'got={got} want={want}')
    if not ok:
        fail += 1
print()
print(f'通过 {len(CASES)-fail}/{len(CASES)}')
raise SystemExit(1 if fail else 0)
