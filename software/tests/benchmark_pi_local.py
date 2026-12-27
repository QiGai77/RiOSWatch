"""Reproducible latency benchmark using real Pi SDK faux provider and local files.
No model/network account calls; timings are host-specific, not wearable measurements.
"""
import sys,time,statistics,json
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from gateway.test_pi_bridge import ActualPiHTTP,until
t=ActualPiHTTP()
t.setUp()
try:
    def timed(fn):
        start=time.perf_counter()
        x=fn()
        return (time.perf_counter()-start)*1000,x
    assert t.plan("warm","warmup")[0]==200
    chat=[];review=[];continuation=[]
    (t.g.inbox/"other.txt").write_text("benchmark second")
    for i in range(12):
        elapsed,r=timed(lambda:t.plan(f"chat-{i}","hello")); assert r[0]==200,r
        chat.append(elapsed)
        elapsed,r=timed(lambda:t.plan(f"seq-{i}","hash report.txt then hash other.txt"));assert r[0]==200,r
        review.append(elapsed)
        p=r[1]["proposal"]
        start=time.perf_counter();assert t.decide(p,f"approve-{i}")[0]==200
        p2=until(lambda:t.g.snapshot()["proposal"]);continuation.append((time.perf_counter()-start)*1000)
        assert p2["id"]!=p["id"]
        assert t.decide(p2,f"deny-{i}","reject")[0]==200
        until(lambda:not t.provider.turns)
    print(json.dumps({name:{"median_ms":round(statistics.median(arr),1),"max_ms":round(max(arr),1),"samples":len(arr)} for name,arr in (("chat",chat),("first_review",review),("next_review",continuation))}))
finally:t.tearDown()
