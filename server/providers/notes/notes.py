import fcntl
import json
import os
import re
import threading
import time
import unicodedata
from contextlib import contextmanager

from config.logger import setup_logging
from plugins_func.register import Action, ActionResponse, ToolType, register_function

TAG = __name__
logger = setup_logging()

DEFAULT_VAULT = "notes"
DEFAULT_FOLDER = "Anduril"
MAX_FILE_BYTES = 200_000
MAX_SCAN_BYTES = 1_000_000
MAX_READ_CHARS = 6000
READ_HEAD_CHARS = 1500
MAX_TEXT_CHARS = 500
MAX_RESULTS = 5
MAX_LINES = 3
MAX_LINE_CHARS = 200
MAX_LISTED = 50
LOCK_FILE = "anduril-notes.lock"
LOCK_WAIT_SECONDS = 5
NOTE_NAME = re.compile(r"\w[\w .,()'&-]{0,79}")
WINDOWS_RESERVED = re.compile(r"(?i)(con|prn|aux|nul|com[1-9]|lpt[1-9])( *\..*)?")
NOT_SET_UP = "The owner's notes are not set up yet: tell the owner, and do not retry."
_write_lock = threading.Lock()

NOTES_SEARCH_FUNCTION_DESC = {
    "type": "function",
    "function": {
        "name": "notes_search",
        "description": (
            "Search the owner's notes: an Obsidian folder the owner also reads and edits, with one "
            "note per project or topic. Call it before answering about one of the owner's projects, "
            "plans, or anything they asked you to remember. Returns the matching notes and lines; "
            "read a whole note with notes_read. An empty query lists the notes."
        ),
        "parameters": {
            "type": "object",
            "properties": {
                "query": {
                    "type": "string",
                    "description": "Words to look for, such as a project's name.",
                },
            },
            "required": [],
        },
    },
}

NOTES_READ_FUNCTION_DESC = {
    "type": "function",
    "function": {
        "name": "notes_read",
        "description": "Read one of the owner's notes by its name, as notes_search returns it.",
        "parameters": {
            "type": "object",
            "properties": {
                "note": {"type": "string", "description": "The note's name."},
            },
            "required": ["note"],
        },
    },
}

NOTES_APPEND_FUNCTION_DESC = {
    "type": "function",
    "function": {
        "name": "notes_append",
        "description": (
            "Add one dated line to one of the owner's notes, creating the note if there is none. "
            "Keep one note per project or topic, named like it (search first and reuse the name). "
            "Call it when the owner asks you to remember something, or tells you lasting news about "
            "a project: a decision, a step done, what comes next. Write the line in Spanish, short "
            "and on its own. Never for commands already carried out, greetings or small talk. "
            "It never changes or deletes what is already written."
        ),
        "parameters": {
            "type": "object",
            "properties": {
                "note": {"type": "string", "description": "The note's name, such as the project's name."},
                "text": {"type": "string", "description": "The line to add, up to 500 characters."},
            },
            "required": ["note", "text"],
        },
    },
}


def fold(text):
    decomposed = unicodedata.normalize("NFKD", text or "")
    return "".join(c for c in decomposed if not unicodedata.combining(c)).casefold()


def inside(root, path):
    return os.path.commonpath([root, os.path.realpath(path)]) == root


def locations(conn):
    config = (conn.config.get("plugins", {}) or {}).get("notes", {}) or {}
    vault = os.path.realpath(config.get("path") or DEFAULT_VAULT)
    return vault, os.path.join(vault, config.get("folder") or DEFAULT_FOLDER)


def is_set_up(vault):
    return os.path.isdir(os.path.join(vault, ".git"))


def folder_root(vault, folder):
    if os.path.islink(folder) or not os.path.isdir(folder) or not inside(vault, folder):
        return None
    return os.path.realpath(folder)


def note_files(vault, folder):
    root = folder_root(vault, folder)
    if root is None:
        return []
    found = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(
            d for d in dirnames if not d.startswith(".") and not os.path.islink(os.path.join(dirpath, d))
        )
        for filename in sorted(filenames):
            path = os.path.join(dirpath, filename)
            if filename.startswith(".") or not filename.lower().endswith(".md"):
                continue
            if os.path.islink(path) or not os.path.isfile(path) or not inside(root, path):
                continue
            name = os.path.relpath(path, root)[:-3].replace(os.sep, "/")
            found.append((name, path))
    return sorted(found)


def find_note(files, note):
    key = fold((note or "").strip().strip("/"))
    if key.endswith(".md"):
        key = key[:-3]
    if not key:
        return None
    for name, path in files:
        if fold(name) == key:
            return name, path
    for name, path in files:
        if fold(name.rsplit("/", 1)[-1]) == key:
            return name, path
    return None


def read_note(path):
    size = os.path.getsize(path)
    with open(path, "rb") as note_file:
        if size <= MAX_SCAN_BYTES:
            return note_file.read().decode("utf-8", errors="replace")
        head = note_file.read(READ_HEAD_CHARS * 4)
        note_file.seek(-MAX_READ_CHARS * 4, os.SEEK_END)
        tail = note_file.read()
    return head.decode("utf-8", errors="replace") + "\n" + tail.decode("utf-8", errors="replace")


def shorten(text):
    if len(text) <= MAX_READ_CHARS:
        return text
    tail_chars = MAX_READ_CHARS - READ_HEAD_CHARS
    return text[:READ_HEAD_CHARS] + "\n[…]\n" + text[-tail_chars:]


def reply(result):
    if not isinstance(result, str):
        result = json.dumps(result, ensure_ascii=False)
    return ActionResponse(Action.REQLLM, result, None)


def search(vault, folder, query):
    files = note_files(vault, folder)
    words = re.findall(r"\w+", fold(query))
    words = [w for w in words if len(w) >= 3] or words
    if not words:
        return {"notes": [name for name, _ in files][:MAX_LISTED]}
    hits = []
    for name, path in files:
        content = read_note(path) if os.path.getsize(path) <= MAX_SCAN_BYTES else ""
        lines = [line.strip() for line in content.splitlines() if line.strip()]
        lines = [line for line in lines if any(w in fold(line) for w in words)]
        title_hits = sum(w in fold(name) for w in words)
        if title_hits or lines:
            score = title_hits * 3 + len(lines)
            hits.append((-score, name, [line[:MAX_LINE_CHARS] for line in lines[:MAX_LINES]]))
    hits.sort()
    return {
        "query": query.strip(),
        "results": [{"note": name, "lines": lines} for _, name, lines in hits[:MAX_RESULTS]],
    }


class NotesBusy(Exception):
    pass


@contextmanager
def vault_lock(vault):
    descriptor = os.open(os.path.join(vault, ".git", LOCK_FILE), os.O_RDWR | os.O_CREAT, 0o644)
    try:
        deadline = time.monotonic() + LOCK_WAIT_SECONDS
        while True:
            try:
                fcntl.flock(descriptor, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                if time.monotonic() >= deadline:
                    raise NotesBusy() from None
                time.sleep(0.05)
        yield
    finally:
        os.close(descriptor)


def append(vault, folder, note, text):
    text = " ".join((text or "").split())
    if not text or len(text) > MAX_TEXT_CHARS:
        return f"Not saved: the text must have between 1 and {MAX_TEXT_CHARS} characters."
    match = find_note(note_files(vault, folder), note)
    if match:
        name, path = match
    else:
        name = unicodedata.normalize("NFKC", (note or "").strip())
        if name.lower().endswith(".md"):
            name = name[:-3].rstrip()
        if not NOTE_NAME.fullmatch(name) or name.endswith(".") or WINDOWS_RESERVED.fullmatch(name):
            return "Not saved: a note name has letters, numbers, spaces and simple punctuation, up to 80 characters."
        if os.path.lexists(folder) and folder_root(vault, folder) is None:
            return "Not saved: the notes folder is not a plain folder."
        path = os.path.join(folder, name + ".md")
    line = f"- {time.strftime('%Y-%m-%d')}: {text}\n"
    with _write_lock, vault_lock(vault):
        created = not os.path.lexists(path)
        if created:
            os.makedirs(folder, exist_ok=True)
            content = f"# {name}\n\n{line}"
        else:
            if os.path.islink(path) or not os.path.isfile(path):
                return "Not saved: that note is not a plain file."
            size = os.path.getsize(path)
            if size + len(line.encode("utf-8")) + 1 > MAX_FILE_BYTES:
                return "Not saved: that note is full; the owner can split it in Obsidian."
            with open(path, "rb") as note_file:
                note_file.seek(max(size - 1, 0))
                last = note_file.read(1)
            content = line if last in (b"", b"\n") else "\n" + line
        flags = os.O_WRONLY | os.O_APPEND | os.O_CREAT | getattr(os, "O_NOFOLLOW", 0)
        if created:
            flags |= os.O_EXCL
        descriptor = os.open(path, flags, 0o644)
        with os.fdopen(descriptor, "w", encoding="utf-8") as note_file:
            note_file.write(content)
    logger.bind(tag=TAG).info(f"Note {'created' if created else 'appended'}: {len(text)} characters")
    return {"saved": True, "note": name}


def read_failed(e):
    logger.bind(tag=TAG).error(f"Notes not read: {type(e).__name__}")
    return reply("The notes could not be read just now, maybe while they synced: try once more.")


@register_function("notes_search", NOTES_SEARCH_FUNCTION_DESC, ToolType.SYSTEM_CTL)
async def notes_search(conn, query=""):
    vault, folder = locations(conn)
    if not is_set_up(vault):
        return reply(NOT_SET_UP)
    try:
        return reply(search(vault, folder, query or ""))
    except OSError as e:
        return read_failed(e)


@register_function("notes_read", NOTES_READ_FUNCTION_DESC, ToolType.SYSTEM_CTL)
async def notes_read(conn, note=None):
    vault, folder = locations(conn)
    if not is_set_up(vault):
        return reply(NOT_SET_UP)
    try:
        files = note_files(vault, folder)
        match = find_note(files, note)
        if not match:
            return reply({"found": False, "notes": [name for name, _ in files][:MAX_LISTED]})
        name, path = match
        return reply({"note": name, "text": shorten(read_note(path))})
    except OSError as e:
        return read_failed(e)


@register_function("notes_append", NOTES_APPEND_FUNCTION_DESC, ToolType.SYSTEM_CTL)
async def notes_append(conn, note=None, text=None):
    vault, folder = locations(conn)
    if not is_set_up(vault):
        return reply(NOT_SET_UP)
    try:
        return reply(append(vault, folder, note, text))
    except NotesBusy:
        return reply("Not saved: the notes are busy syncing; try once more in a moment.")
    except OSError as e:
        logger.bind(tag=TAG).error(f"Note not saved: {type(e).__name__}")
        return reply("Not saved: the notes could not be written. Tell the owner.")
