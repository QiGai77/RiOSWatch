"""Private owner client: manage memory, reminders and explicitly share context."""
import argparse
import datetime as dt
import json
import os
import secrets
import sys
from .agent_v2.client import Client,show

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--url",default="http://127.0.0.1:8765");p.add_argument("--ca")
    subs=p.add_subparsers(dest="cmd",required=True)
    for cmd in ("memory-list","reminder-list","phone-alerts-show","automation-list"):subs.add_parser(cmd)
    q=subs.add_parser("remember");q.add_argument("id");q.add_argument("kind",choices=("note","preference","project","task","short"));q.add_argument("text");q.add_argument("--revision",help="Exact revision for an explicitly selected update")
    q=subs.add_parser("forget");q.add_argument("id");q.add_argument("--revision",help="Exact revision for an explicitly selected deletion")
    q=subs.add_parser("search");q.add_argument("query");q.add_argument("--kind",choices=("note","preference","project","task","short"))
    q=subs.add_parser("ask");q.add_argument("message");q.add_argument("--memory",action="append",required=True)
    q=subs.add_parser("cancel");q.add_argument("request_id")
    q=subs.add_parser("remind");q.add_argument("id");q.add_argument("title");q.add_argument("at",help="ISO 8601 date with explicit UTC offset, e.g. 2027-01-01T09:00:00+08:00")
    flags=q.add_mutually_exclusive_group();flags.add_argument("--offline",dest="offline",action="store_true",help="Opt in to a generic offline wrist cue within six hours; no title cached");flags.add_argument("--online-only",dest="offline",action="store_false",help="Disable offline cue");q.set_defaults(offline=None)
    q=subs.add_parser("reminder-delete");q.add_argument("id")
    q=subs.add_parser("schedule");q.add_argument("id");q.add_argument("title");q.add_argument("at",help="ISO 8601 first occurrence, explicit UTC offset");q.add_argument("--interval-seconds",type=int,required=True);q.add_argument("--hash-file",help="Exact selected local Gateway inbox filename; omit for recurring reminder");q.add_argument("--confirm",action="store_true")
    q=subs.add_parser("hook");q.add_argument("id");q.add_argument("title");q.add_argument("event",choices=("completed","failed","cancelled"));q.add_argument("--match",default="",help="Literal task title filter");q.add_argument("--confirm",action="store_true")
    q=subs.add_parser("automation-delete");q.add_argument("id");q.add_argument("--confirm",action="store_true")
    q=subs.add_parser("phone-alerts")
    q.add_argument("mode",choices=("all","important","off"))
    q.add_argument("--package",action="append",default=[])
    q.add_argument("--keyword",action="append",default=[])
    q.add_argument("--calls",choices=("yes","no"),required=True)
    q=subs.add_parser("task-alerts");q.add_argument("enabled",choices=("yes","no"))
    q=subs.add_parser("quiet-hours");q.add_argument("--enabled",choices=("yes","no"),required=True);q.add_argument("--start-min",type=int,default=1320);q.add_argument("--end-min",type=int,default=420);q.add_argument("--utc-offset-min",type=int,default=0)
    a=p.parse_args();token=os.getenv("RIO_GATEWAY_TOKEN")
    if not token:p.error("Set RIO_GATEWAY_TOKEN in your own environment.")
    try:
        c=Client(a.url,token,a.ca)
        def req(path,data=None):return c.request("/v1/personal/"+path,data)
        if a.cmd=="memory-list":r=req("memory")
        elif a.cmd=="reminder-list":r=req("reminders")
        elif a.cmd=="automation-list":r=req("automations")
        elif a.cmd in ("schedule","hook","automation-delete"):
            if a.cmd=="schedule":
                moment=dt.datetime.fromisoformat(a.at)
                if moment.tzinfo is None:raise ValueError("Explicit timezone offset required")
                action={"kind":"hash","name":a.hash_file} if a.hash_file else {"kind":"reminder"}
                rule={"id":a.id,"title":a.title,"kind":"schedule","interval_s":a.interval_seconds,"first_due":int(moment.timestamp()),"action":action};dest="automations/put"
            elif a.cmd=="hook":rule={"id":a.id,"title":a.title,"kind":"hook","event":a.event,"match":a.match};dest="automations/put"
            else:rule={"id":a.id};dest="automations/delete"
            previous=next((x for x in req("automations")["rules"] if x["id"]==a.id),None)
            if a.cmd=="automation-delete" and previous is None:print("No matching automation.");return 0
            if previous:show({"existing":previous})
            show({"proposed":rule})
            if not a.confirm and input("Type APPLY to confirm this exact recurring rule change: ")!="APPLY":print("No change.");return 0
            r=req(dest,{**rule,"confirm":True,"expected_revision":previous["revision"] if previous else None})
        elif a.cmd in ("remember","forget"):
            revision=a.revision
            if revision is None:
                old=req("memory/get",{"id":a.id})["record"]
                if old is not None:
                    show(old) # explicitly requested owner-local review only
                    action="UPDATE" if a.cmd=="remember" else "DELETE"
                    if input("Type "+action+" to confirm this exact note version: ")!=action:
                        print("No change.");return 0
                    revision=old["revision"]
                elif a.cmd=="forget":
                    print("No matching note.");return 0
                # Otherwise create-only (null): a concurrent insert conflicts.
            fields={"id":a.id,"confirm":True,"expected_revision":revision}
            if a.cmd=="remember":r=req("memory/put",{**fields,"kind":a.kind,"text":a.text})
            else:r=req("memory/delete",fields)
        elif a.cmd=="search":r=req("memory/search",{"query":a.query,"kind":a.kind})
        elif a.cmd=="remind":
            moment=dt.datetime.fromisoformat(a.at)
            if moment.tzinfo is None:raise ValueError("Explicit timezone offset required")
            reminder={"id":a.id,"title":a.title,"due_at":int(moment.timestamp()),"confirm":True}
            if a.offline is not None:reminder["offline"]=a.offline
            r=req("reminders/put",reminder)
        elif a.cmd=="reminder-delete":r=req("reminders/delete",{"id":a.id,"confirm":True})
        elif a.cmd=="phone-alerts-show":r=req("phone-alerts")
        elif a.cmd=="phone-alerts":r=req("phone-alerts",{"confirm":True,"settings":{"mode":a.mode,"packages":a.package,"keywords":a.keyword,"allow_calls":a.calls=="yes"}})
        elif a.cmd=="task-alerts":r=req("task-alerts",{"confirm":True,"enabled":a.enabled=="yes"})
        elif a.cmd=="quiet-hours":r=req("reminders/quiet",{"confirm":True,"settings":{"enabled":a.enabled=="yes","start_min":a.start_min,"end_min":a.end_min,"utc_offset_min":a.utc_offset_min}})
        elif a.cmd=="cancel":r=req("context/cancel",{"request_id":a.request_id})
        else:
            preview=req("context/preview",{"message":a.message,"ids":a.memory})
            show(preview)
            print("Selected notes and message will be sent to the shown Pi provider. A real provider may charge or retain data. Tools are blocked.")
            if input("Type SHARE to authorize this exact request: ")!="SHARE":
                print("Not shared.");return 0
            rid=secrets.token_hex(16);print("Request ID:",rid,flush=True)
            r=req("context/ask",{"request_id":rid,"message":a.message,"ids":a.memory,"digest":preview["digest"],"confirm":True})
        show(r);return 0
    except (OSError,EOFError,ValueError,KeyError) as e:print(str(e),file=sys.stderr);return 1
if __name__=="__main__":raise SystemExit(main())
