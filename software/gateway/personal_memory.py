"""Owner-private, explicitly managed personal memory; shared with Agent V2."""
from contextlib import contextmanager
import os,re,secrets,sqlite3,time
from pathlib import Path

if __package__:
    from .rio_gateway import APIError
else:
    from rio_gateway import APIError

MEMORY_ID=re.compile(r"[A-Za-z0-9_-]{1,40}\Z")
KINDS={"note","preference","project","task","short"}
REVISION=re.compile(r"[a-f0-9]{24}\Z")
_UNCONDITIONAL=object()
def revision_ok(value,create=False):
    if create and value is None:return value
    if not isinstance(value,str) or not REVISION.fullmatch(value):fail("bad_memory_revision")
    return value

def fail(code,status=400):raise APIError(status,code)

def mutation_condition(data,fields):
    """HTTP mutations require one explicit concurrency policy, never an implicit fallback."""
    if type(data) is not dict:fail("bad_fields")
    names=set(data);base=set(fields)
    if names==base|{"expected_revision"}:
        return {"expected_revision":data["expected_revision"]}
    if names==base|{"unconditional"} and data["unconditional"] is True:
        return {}
    fail("bad_fields")

def key_ok(key):
    if not isinstance(key,str) or not MEMORY_ID.fullmatch(key):fail("bad_memory_id")
    return key

def bounded(text,limit,empty=False):
    if not isinstance(text,str) or not empty and not text.strip() or any(ord(c)<32 and c not in "\r\n\t" for c in text):
        fail("bad_string")
    try:size=len(text.encode("utf-8"))
    except UnicodeError:fail("bad_string")
    if size>limit:fail("text_limit",413)
    return text

class Memory:
    """Legacy API remains compatible; typed owner notes share the same database."""
    def __init__(self,root):
        root=Path(root)
        root.mkdir(mode=0o700,parents=True,exist_ok=True)
        if root.is_symlink() or not root.is_dir():raise ValueError("invalid memory root")
        os.chmod(root,0o700)
        self.db=root/"memory.sqlite3"
        if self.db.is_symlink():raise ValueError("Memory DB symlink")
        with self.connection() as c:
            c.execute("BEGIN IMMEDIATE")
            c.execute("CREATE TABLE IF NOT EXISTS memory (id TEXT PRIMARY KEY, text TEXT NOT NULL, updated INTEGER NOT NULL, kind TEXT NOT NULL DEFAULT 'note', revision TEXT NOT NULL DEFAULT '')")
            cols={r[1] for r in c.execute("PRAGMA table_info(memory)")}
            if "kind" not in cols:c.execute("ALTER TABLE memory ADD COLUMN kind TEXT NOT NULL DEFAULT 'note'")
            if "revision" not in cols:c.execute("ALTER TABLE memory ADD COLUMN revision TEXT NOT NULL DEFAULT ''")
            # Older rows had the empty default. Assign a distinct persisted
            # revision under the same write lock, without changing content/date.
            for (key,) in c.execute("SELECT id FROM memory WHERE revision=''").fetchall():
                c.execute("UPDATE memory SET revision=? WHERE id=?",(secrets.token_hex(12),key))
        os.chmod(self.db,0o600)
    @contextmanager
    def connection(self):
        c=sqlite3.connect(str(self.db),timeout=3)
        try:
            c.execute("PRAGMA secure_delete=ON")
            with c:yield c
        finally:c.close()
    def put(self,key,value,kind=None,*,expected_revision=_UNCONDITIONAL):
        key_ok(key);bounded(value,2048)
        if expected_revision is not _UNCONDITIONAL:revision_ok(expected_revision,create=True)
        if kind is not None and (not isinstance(kind,str) or kind not in KINDS):fail("bad_memory_kind")
        with self.connection() as c:
            c.execute("BEGIN IMMEDIATE")
            old=c.execute("SELECT text,kind,revision FROM memory WHERE id=?",(key,)).fetchone()
            if expected_revision is not _UNCONDITIONAL and (old[2] if old else None)!=expected_revision:
                fail("memory_revision_conflict",409)
            if old is None and c.execute("SELECT COUNT(*) FROM memory").fetchone()[0]>=64:fail("memory_limit",429)
            category=kind or (old[1] if old else "note")
            if old and old[:2]==(value,category) and old[2]:return
            c.execute("INSERT OR REPLACE INTO memory(id,text,updated,kind,revision) VALUES (?,?,?,?,?)",
                (key,value,int(time.time()),category,secrets.token_hex(12)))
    def remove(self,key,*,expected_revision=_UNCONDITIONAL):
        key_ok(key)
        if expected_revision is not _UNCONDITIONAL:revision_ok(expected_revision)
        with self.connection() as c:
            c.execute("BEGIN IMMEDIATE")
            if expected_revision is not _UNCONDITIONAL:
                result=c.execute("DELETE FROM memory WHERE id=? AND revision=?",(key,expected_revision))
                if result.rowcount!=1:fail("memory_revision_conflict",409)
            else:c.execute("DELETE FROM memory WHERE id=?",(key,))
    def get(self,key):
        with self.connection() as c:
            row=c.execute("SELECT id,text,updated,kind,revision FROM memory WHERE id=?",(key_ok(key),)).fetchone()
            return dict(zip(("id","text","updated","kind","revision"),row)) if row else None
    def records(self):
        with self.connection() as c:
            return [dict(zip(("id","text","updated","kind","revision"),row)) for row in c.execute("SELECT id,text,updated,kind,revision FROM memory ORDER BY id")]
    def watch_summary(self):
        """Bounded owner-session metadata; never project raw memory values onto a wrist."""
        with self.connection() as c:
            count=c.execute("SELECT COUNT(*) FROM memory").fetchone()[0]
            rows=c.execute("SELECT id,kind,updated FROM memory ORDER BY updated DESC,id LIMIT 5").fetchall()
        return {"available":True,"count":min(count,2147483647),"items":[{"key":r[0],"kind":r[1] or "memory","updated":r[2]} for r in rows]}
    def list(self):
        return [{k:r[k] for k in ("id","text","updated")} for r in self.records()]
    def select_records(self,ids):
        if not isinstance(ids,list) or len(ids)>6 or any(not isinstance(k,str) or not MEMORY_ID.fullmatch(k) for k in ids) or len(set(ids))!=len(ids):fail("bad_memory_ids")
        rows={r["id"]:r for r in self.records()}
        if any(k not in rows for k in ids):fail("memory_not_found",404)
        return [rows[k] for k in ids]
    def select(self,ids):
        return [{k:r[k] for k in ("id","text")} for r in self.select_records(ids)]
    def search(self,query,kind=None):
        query=bounded(query,256).casefold().strip()
        if kind is not None and (not isinstance(kind,str) or kind not in KINDS):fail("bad_memory_kind")
        terms=set(re.findall(r"[a-z0-9_]+|[\u3400-\u9fff]+",query))
        cjk="".join(c for c in query if "\u3400"<=c<="\u9fff")
        terms.update(cjk[i:i+2] for i in range(len(cjk)-1))
        if len(cjk)==1:terms.add(cjk)
        results=[]
        for row in self.records():
            if kind and row["kind"]!=kind:continue
            value=(row["id"]+" "+row["text"]).casefold()
            score=(10 if query in value else 0)+sum(1 for t in terms if t in value)
            if score:results.append((score,row))
        results.sort(key=lambda x:(-x[0],-x[1]["updated"],x[1]["id"]))
        return [r for _,r in results[:6]]
