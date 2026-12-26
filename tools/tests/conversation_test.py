"""复刻 ConversationManager 的数据读取逻辑，验证坏数据不再导致崩溃。"""
import sqlite3, os

def safe_int(v, fb=0):
    try: return int(str(v))
    except Exception: return fb

def safe_float(v, fb=0.0):
    try: return float(str(v))
    except Exception: return fb

def safe_str(row, key):
    return row[key] if key in row.keys() and row[key] is not None else ''

def load_conversation(conn, cid):
    """复刻修复后的 loadConversation：返回 (nodeMap, root, leaf)。"""
    conn.row_factory = sqlite3.Row
    rows = conn.execute("SELECT * FROM conversation_nodes WHERE conversation_id=?", (cid,)).fetchall()
    node_map, root, parent_to_children = {}, '', {}
    for row in rows:
        nid = safe_str(row, 'id')
        pid = safe_str(row, 'parent_id')
        role = safe_int(safe_str(row, 'role'), 0)
        content = safe_str(row, 'content')
        reasoning = safe_str(row, 'reasoning')
        stop = safe_int(safe_str(row, 'stop_reason'), 6)
        node_map[nid] = {'id': nid, 'role': role, 'content': content,
                         'reasoning': reasoning, 'parent_id': pid,
                         'stop_reason': stop, 'childIds': []}
        if pid: parent_to_children.setdefault(pid, []).append(nid)
        else: root = nid
    for pid, kids in parent_to_children.items():
        if pid in node_map:
            node_map[pid]['childIds'] = kids
    # 修复点：安全遍历，空会话/悬空指针不再解引用
    leaf = root
    for _ in range(len(node_map) + 1):
        node = node_map.get(leaf)
        if node is None or not node['childIds']:
            break
        nxt = node['childIds'][-1]
        if nxt not in node_map:
            break
        leaf = nxt
    return node_map, root, leaf

results = []
def check(name, cond):
    results.append((name, cond)); print(('PASS' if cond else 'FAIL'), name)

# ── 场景 1：空会话（旧代码这里 nodeMap[""]->childIds 直接段错误）
db = sqlite3.connect(':memory:')
db.execute("CREATE TABLE conversation_nodes (id TEXT, conversation_id TEXT, parent_id TEXT, role INTEGER, content TEXT, reasoning TEXT, stop_reason INTEGER)")
nm, root, leaf = load_conversation(db, 'none')
check('空会话不崩溃', nm == {} and root == '' and leaf == '')

# ── 场景 2：正常链
db2 = sqlite3.connect(':memory:')
db2.execute("CREATE TABLE conversation_nodes (id TEXT, conversation_id TEXT, parent_id TEXT, role INTEGER, content TEXT, reasoning TEXT, stop_reason INTEGER)")
db2.executemany("INSERT INTO conversation_nodes VALUES (?,?,?,?,?,?,?)",
                [('r','c','',2,'sys','',6), ('u','c','r',0,'hi','',6), ('a','c','u',1,'ans','think',1)])
nm, root, leaf = load_conversation(db2, 'c')
check('正常链遍历到叶子', root=='r' and leaf=='a' and nm['a']['childIds']==[])

# ── 场景 3：悬空子节点（parent 指向不存在的 id）
db3 = sqlite3.connect(':memory:')
db3.execute("CREATE TABLE conversation_nodes (id TEXT, conversation_id TEXT, parent_id TEXT, role INTEGER, content TEXT, reasoning TEXT, stop_reason INTEGER)")
db3.executemany("INSERT INTO conversation_nodes VALUES (?,?,?,?,?,?,?)",
                [('r','c','',2,'sys','',6), ('u','c','ghost',0,'hi','',6)])
nm, root, leaf = load_conversation(db3, 'c')
check('悬空父节点不崩溃', 'r' in nm and 'u' in nm)

# ── 场景 4：数字列是 NULL / 非数字
db4 = sqlite3.connect(':memory:')
db4.execute("CREATE TABLE conversation_nodes (id TEXT, conversation_id TEXT, parent_id TEXT, role INTEGER, content TEXT, reasoning TEXT, stop_reason INTEGER)")
db4.executemany("INSERT INTO conversation_nodes VALUES (?,?,?,?,?,?,?)",
                [('r','c','',2,'sys',None,None), ('u','c','r',None,'hi','','abc')])
nm, root, leaf = load_conversation(db4, 'c')
check('空/非法数字退回默认', nm['r']['stop_reason']==6 and nm['u']['role']==0)

# ── 场景 5：缺失列（旧库没有 reasoning）
db5 = sqlite3.connect(':memory:')
db5.execute("CREATE TABLE conversation_nodes (id TEXT, conversation_id TEXT, parent_id TEXT, role INTEGER, content TEXT, stop_reason INTEGER)")
db5.execute("INSERT INTO conversation_nodes VALUES ('r','c','',2,'sys',6)")
nm, root, leaf = load_conversation(db5, 'c')
check('缺失列不抛异常', nm['r']['reasoning']=='')

print()
print(f"通过 {sum(1 for _,c in results if c)}/{len(results)}")
