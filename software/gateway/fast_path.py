"""Deterministic local fast-path intents that bypass LLM & network latency."""
import datetime
import re
import secrets
import time

if __package__:
    from .rio_gateway import APIError
else:
    from rio_gateway import APIError

_PATTERNS = (
    ("brief", re.compile(r"^(?:有什么新消息|今日简报|有啥新消息|帮我看一下进度|catch me up|daily brief)[。.!！?？]?$", re.I)),
    ("stop_all_tasks", re.compile(r"^(?:停止所有任务|取消所有任务|全部停止|stop all tasks|cancel all tasks)[。.!！?？]?$", re.I)),
    ("stop_task", re.compile(r"^(?:停止(?:当前)?任务|取消(?:当前)?任务|stop(?: current)? task|cancel(?: current)? task)[。.!！?？]?$", re.I)),
    ("task_status", re.compile(r"^(?:任务状态|查看任务|当前任务|task status|list tasks)[。.!！?？]?$", re.I)),
    ("unread_notifications", re.compile(r"^(?:未读通知|查看通知|有什么通知|unread notifications|check notifications)[。.!！?？]?$", re.I)),
    ("weather", re.compile(r"^(?:天气|查天气|今天天气|weather|check weather)[。.!！?？]?$", re.I)),
    ("current_time", re.compile(r"^(?:现在几点|几点了|当前时间|what time is it|current time)[。.!！?？]?$", re.I)),
)
_REMINDER_ZH = re.compile(r"^(\d{1,3})\s*(?:分钟|分)后提醒我\s*(.+?)[。.!！?？]?$")
_REMINDER_EN = re.compile(r"^remind me in (\d{1,3})\s*min(?:ute)?s?\s+(?:to\s+)?(.+?)[.!?]?$", re.I)


def match_fast_path(message):
    if not isinstance(message, str):
        return None
    text = message.strip()
    explicit = re.fullmatch(r"(?:停止任务|取消任务|stop task|cancel task)\s*#?([1-9][0-9]{0,9})[。.!！?？]?", text, re.I)
    if explicit:
        return ("stop_task", int(explicit.group(1)))
    for intent, pattern in _PATTERNS:
        if pattern.fullmatch(text):
            return intent
    for pattern in (_REMINDER_ZH, _REMINDER_EN):
        m = pattern.fullmatch(text)
        if m:
            mins = int(m.group(1))
            title = m.group(2).strip()
            if 1 <= mins <= 720 and title and len(title) <= 79:
                return ("quick_reminder", mins, title)
    return None


def execute_fast_path(gateway, matched, *, wall=time.time):
    if isinstance(matched, tuple) and matched[0] == "quick_reminder":
        _, mins, title = matched
        personal = getattr(gateway, "personal", None)
        if personal is None or getattr(personal, "reminders", None) is None:
            return {"intent": "quick_reminder", "text": "Reminders unavailable."}
        due = int(wall() + mins * 60)
        try:
            personal.reminders.put(f"fast-{secrets.token_hex(4)}", title, due)
        except Exception:
            return {"intent": "quick_reminder", "text": "Could not schedule reminder."}
        return {"intent": "quick_reminder", "text": f"Reminder set in {mins}m: {title}"}

    intent = matched[0] if isinstance(matched, tuple) else matched
    if intent == "brief":
        with gateway.cv:
            jobs = [t.copy() for t in gateway.tasks.values()
                    if t["state"] in ("queued", "running", "paused")]
        lines = []
        if jobs:
            job = next((t for t in jobs if t["state"] == "running"), jobs[0])
            progress = job.get("progress")
            pct = f" {progress}%" if isinstance(progress, int) and 0 <= progress <= 100 else ""
            lines.append(f"#{job['id']} {job.get('title','')[:16]} {job['state']}{pct}")
            if len(jobs) > 1:
                lines.append(f"+{len(jobs)-1} more in Tasks")
        else:
            lines.append("No active tasks")
        try:
            now = int(wall())
            upcoming = next((r for r in gateway.personal.reminders.list()
                             if not r["delivered_at"] and r["due_at"] >= now), None)
            if upcoming:
                minutes = (upcoming["due_at"] - now + 59) // 60
                lines.append(f"In {minutes} min: {upcoming['title'][:20]}")
            else:
                lines.append("No upcoming reminders")
        except Exception:
            lines.append("Reminders unavailable")
        try:
            snap = gateway.watch.handle("GET", "/v1/watch/notifications", None, authenticated=True)
            lines.append(f"{snap['unread']} unread")
        except Exception:
            lines.append("Inbox unavailable")
        return {"intent": intent, "text": "\n".join(lines)}

    if intent == "current_time":
        now = datetime.datetime.fromtimestamp(wall())
        return {"intent": intent, "text": f"Current time: {now:%H:%M} ({now:%Y-%m-%d})"}

    if intent in ("task_status", "stop_task", "stop_all_tasks"):
        with gateway.cv:
            active = [t.copy() for t in gateway.tasks.values()
                      if t["state"] in ("queued", "running", "paused")]
            recent = [t.copy() for t in list(gateway.tasks.values())[-3:]] if not active else []
        if intent == "task_status":
            rows = active or recent
            if not rows:
                return {"intent": intent, "text": "No active tasks."}

            def describe(t):
                progress = t.get("progress")
                pct = f" {progress}%" if isinstance(progress, int) and 0 <= progress <= 100 else ""
                return f"#{t['id']} {t.get('title', '')[:20]} {t['state']}{pct}"

            prefix = f"{len(active)} active" if active else "Recent"
            return {"intent": intent, "text": prefix + "\n" + "\n".join(map(describe, rows[-3:]))}

        if isinstance(matched, tuple):
            active = [t for t in active if t["id"] == matched[1]]
            if not active:
                return {"intent": intent, "text": f"Task #{matched[1]} is not active."}
        if not active:
            return {"intent": intent, "text": "No active tasks."}
        if intent == "stop_task" and len(active) > 1:
            choices = "\n".join(f"#{t['id']} {t.get('title', '')[:20]}" for t in active[-3:])
            return {"intent": intent, "text": f"Choose in Tasks or say Stop task #ID\n{choices}"}

        counts = {"Stopped": 0, "Pending": 0, "Failed": 0}
        for task in active:
            tid = task["id"]
            try:
                result = gateway.action({"request_id": f"fp-stop-{secrets.token_hex(6)}",
                                         "action": "cancel", "task_id": tid,
                                         "session_epoch": gateway.epoch})
                status = "Stopped" if result.get("state") == "cancelled" else "Pending"
            except APIError:
                status = "Failed"
            counts[status] += 1
        if len(active) == 1:
            label = {"Stopped": "Stopped", "Pending": "Stop requested for", "Failed": "Could not stop"}[status]
            message = f"{label} task #{tid}"
        else:
            message = " · ".join(f"{key}: {n}" for key, n in counts.items() if n)
        return {"intent": intent, "text": message}

    if intent == "unread_notifications":
        try:
            snap = gateway.watch.handle("GET", "/v1/watch/notifications", None, authenticated=True)
        except Exception:
            return {"intent": intent, "text": "Notifications unavailable."}
        items = [i for i in (snap.get("items") or []) if isinstance(i, dict) and not i.get("read")]
        if not items:
            return {"intent": intent, "text": "No unread notifications."}
        titles = ", ".join(str(i.get("title") or i.get("app") or "Notice")[:40] for i in items[:3])
        return {"intent": intent, "text": f"{len(items)} unread: {titles}"}

    if intent == "weather":
        try:
            w = gateway.watch.handle("GET", "/v1/watch/weather", None, authenticated=True)
        except Exception:
            return {"intent": intent, "text": "Weather unavailable."}
        if not isinstance(w, dict) or w.get("status") != "available":
            return {"intent": intent, "text": "Weather unavailable."}
        loc = w.get("location") or "Local"
        current = w.get("current") or w
        temp = current.get("temperature_c")
        cond = current.get("description") or current.get("condition") or w.get("summary") or ""
        parts = [str(loc)]
        if temp is not None:
            parts.append(f"{temp}°C")
        if cond:
            parts.append(str(cond))
        return {"intent": intent, "text": "Weather: " + " · ".join(parts)}

    return None
