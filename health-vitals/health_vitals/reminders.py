"""Reminder due-evaluation, state transitions, and medication-dose completion."""

from collections.abc import Callable
from datetime import datetime, timedelta
from typing import TYPE_CHECKING, Any

if TYPE_CHECKING:
    from .database import DatabaseManager


def _as_local(value: datetime, now: datetime) -> datetime:
    if value.tzinfo is None and now.tzinfo is not None:
        return value.replace(tzinfo=now.tzinfo)
    return value


def reminder_is_due(reminder: dict[str, Any], now: datetime) -> bool:
    """True when a saved reminder should be shown at `now`.

    A reminder is due after its clock time, or after a snooze expires.
    Completing it or prompting it once hides it for the rest of that day.
    """
    if not reminder.get("enabled"):
        return False
    if (reminder.get("last_done") or "") == now.date().isoformat():
        return False

    snooze: datetime | None = None
    snooze_raw = reminder.get("snooze_until") or ""
    if snooze_raw:
        snooze = _as_local(datetime.fromisoformat(snooze_raw), now)
        if now < snooze:
            return False

    hour_text, minute_text = str(reminder["time_hhmm"]).split(":")
    scheduled = now.replace(hour=int(hour_text), minute=int(minute_text), second=0, microsecond=0)
    if snooze is None and now < scheduled:
        return False

    prompted_raw = reminder.get("last_prompted") or ""
    if prompted_raw:
        prompted = _as_local(datetime.fromisoformat(prompted_raw), now)
        if snooze is not None:
            if prompted >= snooze:
                return False
        elif prompted.date() == now.date():
            return False
    return True


class ReminderScheduler:
    """Evaluates due reminders, applies done/snooze/dismiss transitions, and logs named doses."""

    def __init__(self, db: "DatabaseManager", snooze_minutes: int = 15):
        self.db = db
        self.snooze_minutes = snooze_minutes

    def due_reminders(self, profile_id: int, now: datetime) -> list[dict[str, Any]]:
        return [row for row in self.db.list_reminders(profile_id) if reminder_is_due(row, now)]

    def process_due(
        self,
        profile_id: int,
        now: datetime,
        prompt: Callable[[dict[str, Any]], str],
    ) -> int:
        """Prompt each due reminder and apply its transition. Returns count processed."""
        due = self.due_reminders(profile_id, now)
        for reminder in due:
            self.db.mark_reminder_prompted(reminder["id"], now)
            choice = prompt(reminder)
            if choice == "done":
                self.db.complete_reminder(reminder["id"], now.date().isoformat())
                self._log_medication_if_named(profile_id, reminder, now)
            elif choice == "snooze":
                self.db.snooze_reminder(reminder["id"], now + timedelta(minutes=self.snooze_minutes))
        return len(due)

    def _log_medication_if_named(self, profile_id: int, reminder: dict[str, Any], when: datetime) -> None:
        if reminder.get("kind") != "medication":
            return
        subject = (reminder.get("subject") or "").strip().lower()
        if not subject:
            return
        for medication in self.db.list_medications(profile_id):
            if medication["name"].strip().lower() == subject:
                self.db.log_medication_dose(medication["id"], profile_id, when)
                return
