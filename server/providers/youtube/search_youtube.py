import html
import json
import re

import httpx

from config.logger import setup_logging
from plugins_func.register import Action, ActionResponse, ToolType, register_function

TAG = __name__
logger = setup_logging()

ENDPOINT = "https://www.googleapis.com/youtube/v3/search"
DEFAULT_MAX_RESULTS = 5
DEFAULT_TIMEOUT = 10.0
CHANNEL_ID = re.compile(r"^[A-Za-z0-9_-]{1,64}$")

SEARCH_YOUTUBE_FUNCTION_DESC = {
    "type": "function",
    "function": {
        "name": "search_youtube",
        "description": (
            "Search YouTube videos to play on the owner's TV. Returns the top results "
            "(video id, title, channel, channel id). Play one with self_tv_control, action "
            "play_youtube and its id as value. Keep the results: for \"el siguiente\" play the "
            "next one without searching again. For \"de ese canal\" search again with that "
            "channel_id; order \"date\" gives the newest videos first."
        ),
        "parameters": {
            "type": "object",
            "properties": {
                "query": {
                    "type": "string",
                    "description": "What to search for, in the owner's words.",
                },
                "channel_id": {
                    "type": "string",
                    "description": "Only videos of this channel id, from an earlier result.",
                },
                "order": {
                    "type": "string",
                    "enum": ["relevance", "date"],
                    "description": "relevance (default) or date (newest first).",
                },
            },
            "required": ["query"],
        },
    },
}


def build_request(api_key, query, channel_id="", order="relevance", max_results=DEFAULT_MAX_RESULTS):
    params = {
        "part": "snippet",
        "type": "video",
        "q": query,
        "maxResults": max(1, min(int(max_results), 10)),
        "order": "date" if order == "date" else "relevance",
        "relevanceLanguage": "es",
    }
    if channel_id and CHANNEL_ID.match(channel_id):
        params["channelId"] = channel_id
    return ENDPOINT, params, {"X-Goog-Api-Key": api_key, "Accept": "application/json"}


def parse_results(data):
    results = []
    for item in data.get("items", []):
        video_id = item.get("id", {}).get("videoId")
        if not video_id:
            continue
        snippet = item.get("snippet", {})
        results.append(
            {
                "id": video_id,
                "title": html.unescape(snippet.get("title", "")),
                "channel": html.unescape(snippet.get("channelTitle", "")),
                "channel_id": snippet.get("channelId", ""),
            }
        )
    return results


def describe_error(status_code, data):
    error = data.get("error", {}) if isinstance(data, dict) else {}
    reasons = {e.get("reason") for e in error.get("errors", []) if isinstance(e, dict)}
    if reasons & {"quotaExceeded", "dailyLimitExceeded", "rateLimitExceeded"}:
        return "The daily YouTube search quota is used up; it resets at midnight Pacific time."
    if reasons & {"keyInvalid", "keyExpired", "forbidden", "accessNotConfigured"} or status_code in (
        400,
        401,
        403,
    ):
        return (
            "YouTube refused the server's API key. The owner must check the key and that "
            "YouTube Data API v3 is enabled for it."
        )
    return f"YouTube search failed (HTTP {status_code}); try again later."


async def search(config, query, channel_id="", order="relevance", client_factory=httpx.AsyncClient):
    api_key = str(config.get("api_key") or "").strip()
    if not api_key:
        return "No YouTube API key is set on the server (plugins.search_youtube.api_key)."
    if not query or not query.strip():
        return "Say what video to search for."
    url, params, headers = build_request(
        api_key, query.strip(), channel_id, order, config.get("max_results", DEFAULT_MAX_RESULTS)
    )
    timeout = float(config.get("timeout", DEFAULT_TIMEOUT))
    try:
        async with client_factory(timeout=httpx.Timeout(timeout, connect=5.0)) as client:
            response = await client.get(url, params=params, headers=headers)
        data = response.json()
    except (httpx.HTTPError, ValueError) as error:
        logger.bind(tag=TAG).error(f"YouTube search failed: {type(error).__name__}")
        return "YouTube did not answer; try again in a moment."
    if response.status_code != 200:
        logger.bind(tag=TAG).error(f"YouTube search failed: HTTP {response.status_code}")
        return describe_error(response.status_code, data)
    results = parse_results(data)
    logger.bind(tag=TAG).info(f"YouTube search: {len(results)} result(s)")
    if not results:
        return f"No YouTube videos found for \"{query.strip()}\"."
    return json.dumps({"query": query.strip(), "results": results}, ensure_ascii=False)


@register_function("search_youtube", SEARCH_YOUTUBE_FUNCTION_DESC, ToolType.SYSTEM_CTL)
async def search_youtube(conn, query=None, channel_id="", order="relevance"):
    config = conn.config.get("plugins", {}).get("search_youtube", {}) or {}
    return ActionResponse(Action.REQLLM, await search(config, query, channel_id, order), None)
