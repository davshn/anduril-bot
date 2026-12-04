import re

FAILURES = ("ERROR", "NOTFOUND")
CJK = re.compile(r"[　-鿿＀-￯]")
NO_REASON = "the tool failed without saying why"
NOT_LISTED = "this tool is not available yet; tell the owner in one short sentence and do not call it again now"
KNOWN = (
    ("不存在", NOT_LISTED),
    ("超时", "the belly did not answer in time"),
    ("未准备就绪", "the belly's tools are not ready yet"),
    ("未初始化", "the belly's tools are not ready yet"),
)


def content_error(raw_result):
    """The error text of a tool result that carries it in content[0].text, as the belly does."""
    content = raw_result.get("content") if isinstance(raw_result, dict) else None
    if isinstance(content, list) and content and isinstance(content[0], dict):
        text = content[0].get("text")
        if isinstance(text, str) and text.strip():
            return text.strip()
    return NO_REASON


def _explain(text):
    text = str(text or "").strip()
    if not CJK.search(text):
        return text or NO_REASON
    for marker, english in KNOWN:
        if marker in text:
            return english
    return NO_REASON


def for_claude(tool, response):
    """Hands a failed tool call to Claude as a tool result, so it answers in the owner's language.

    Upstream speaks the text of an ERROR or NOTFOUND straight to the owner, often in Chinese."""
    action = getattr(response, "action", None)
    if getattr(action, "name", None) not in FAILURES:
        return response
    text = _explain(response.response or response.result)
    return type(response)(action=type(action)["REQLLM"], result=f"Error from {tool}: {text}")
