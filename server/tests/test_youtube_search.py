import asyncio
import importlib.util
import json
import sys
import types
import unittest
from pathlib import Path

PLUGIN = Path(__file__).resolve().parents[1] / "providers" / "youtube" / "search_youtube.py"
API_KEY = "AIza-EXAMPLE-not-a-real-key"

SEARCH_RESPONSE = {
    "kind": "youtube#searchListResponse",
    "etag": "q1Ee9VxXl9y0TXn2rC1b9oCfL8k",
    "nextPageToken": "CAMQAA",
    "regionCode": "CO",
    "pageInfo": {"totalResults": 1000000, "resultsPerPage": 3},
    "items": [
        {
            "kind": "youtube#searchResult",
            "etag": "a1",
            "id": {"kind": "youtube#video", "videoId": "a-B_9cDeFgH"},
            "snippet": {
                "publishedAt": "2026-11-20T15:00:00Z",
                "channelId": "UCexampleChannel0000001",
                "title": "Lo-fi &amp; chill para estudiar &#39;24/7&#39;",
                "description": "Música tranquila.",
                "channelTitle": "Café &amp; Beats",
                "liveBroadcastContent": "none",
                "publishTime": "2026-11-20T15:00:00Z",
            },
        },
        {
            "kind": "youtube#searchResult",
            "etag": "a2",
            "id": {"kind": "youtube#channel", "channelId": "UCexampleChannel0000002"},
            "snippet": {"title": "A channel, not a video", "channelTitle": "Someone"},
        },
        {
            "kind": "youtube#searchResult",
            "etag": "a3",
            "id": {"kind": "youtube#video", "videoId": "Zz9_-8yY7xX"},
            "snippet": {
                "channelId": "UCexampleChannel0000003",
                "title": "Receta de arepas",
                "channelTitle": "Cocina Fácil",
            },
        },
    ],
}

EMPTY_RESPONSE = {"kind": "youtube#searchListResponse", "pageInfo": {"totalResults": 0}, "items": []}

QUOTA_RESPONSE = {
    "error": {
        "code": 403,
        "message": "The request cannot be completed because you have exceeded your quota.",
        "errors": [{"message": "quota", "domain": "youtube.quota", "reason": "quotaExceeded"}],
    }
}

BAD_KEY_RESPONSE = {
    "error": {
        "code": 400,
        "message": "API key not valid. Please pass a valid API key.",
        "errors": [{"message": "API key not valid.", "domain": "global", "reason": "badRequest"}],
        "status": "INVALID_ARGUMENT",
    }
}


class FakeLogger:
    def __init__(self):
        self.records = []

    def bind(self, **_):
        return self

    def info(self, message):
        self.records.append(("info", message))

    def error(self, message):
        self.records.append(("error", message))


class HTTPError(Exception):
    pass


class ConnectTimeout(HTTPError):
    pass


class Timeout:
    def __init__(self, timeout, connect=None):
        self.timeout = timeout
        self.connect = connect


class FakeResponse:
    def __init__(self, status_code, payload):
        self.status_code = status_code
        self._payload = payload

    def json(self):
        if isinstance(self._payload, Exception):
            raise self._payload
        return self._payload


class FakeClient:
    calls = []
    response = FakeResponse(200, SEARCH_RESPONSE)
    error = None

    def __init__(self, timeout=None):
        self.timeout = timeout

    async def __aenter__(self):
        return self

    async def __aexit__(self, *_):
        return False

    async def get(self, url, params=None, headers=None):
        FakeClient.calls.append({"url": url, "params": params, "headers": headers, "timeout": self.timeout})
        if FakeClient.error:
            raise FakeClient.error
        return FakeClient.response


class Action:
    REQLLM = "REQLLM"


class ActionResponse:
    def __init__(self, action, result=None, response=None):
        self.action = action
        self.result = result
        self.response = response


LOGGER = FakeLogger()
REGISTERED = {}


def load_plugin():
    httpx = types.ModuleType("httpx")
    httpx.AsyncClient = FakeClient
    httpx.HTTPError = HTTPError
    httpx.Timeout = Timeout
    logger_module = types.ModuleType("config.logger")
    logger_module.setup_logging = lambda: LOGGER
    register = types.ModuleType("plugins_func.register")
    register.Action = Action
    register.ActionResponse = ActionResponse
    register.ToolType = types.SimpleNamespace(SYSTEM_CTL="SYSTEM_CTL")

    def register_function(name, desc, kind):
        def decorator(func):
            REGISTERED[name] = (desc, kind, func)
            return func

        return decorator

    register.register_function = register_function
    for name in ("config", "plugins_func"):
        sys.modules.setdefault(name, types.ModuleType(name))
    sys.modules["httpx"] = httpx
    sys.modules["config.logger"] = logger_module
    sys.modules["plugins_func.register"] = register
    spec = importlib.util.spec_from_file_location("search_youtube_plugin", PLUGIN)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


plugin = load_plugin()


def run(config, query="lofi para estudiar", **kwargs):
    conn = types.SimpleNamespace(config={"plugins": {"search_youtube": config}})
    return asyncio.run(plugin.search_youtube(conn, query=query, **kwargs))


class SearchYouTubeTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        FakeClient.calls = []
        FakeClient.response = FakeResponse(200, SEARCH_RESPONSE)
        FakeClient.error = None

    def test_registers_a_server_function_that_needs_the_connection(self):
        desc, kind, _ = REGISTERED["search_youtube"]
        self.assertEqual(kind, "SYSTEM_CTL")
        self.assertEqual(desc["function"]["name"], "search_youtube")
        self.assertEqual(desc["function"]["parameters"]["required"], ["query"])
        self.assertIn("play_youtube", desc["function"]["description"])

    def test_request_sends_the_key_in_a_header_and_never_in_the_url(self):
        result = run({"api_key": API_KEY})
        self.assertEqual(result.action, "REQLLM")
        call = FakeClient.calls[0]
        self.assertEqual(call["url"], "https://www.googleapis.com/youtube/v3/search")
        self.assertEqual(call["headers"]["X-Goog-Api-Key"], API_KEY)
        self.assertNotIn(API_KEY, call["url"])
        self.assertNotIn(API_KEY, json.dumps(call["params"]))
        self.assertEqual(
            call["params"],
            {
                "part": "snippet",
                "type": "video",
                "q": "lofi para estudiar",
                "maxResults": 5,
                "order": "relevance",
                "relevanceLanguage": "es",
            },
        )
        self.assertEqual((call["timeout"].timeout, call["timeout"].connect), (10.0, 5.0))

    def test_channel_order_and_limits(self):
        run({"api_key": API_KEY, "max_results": 50, "timeout": 4}, channel_id="UCexampleChannel0000001", order="date")
        call = FakeClient.calls[0]
        self.assertEqual(call["params"]["channelId"], "UCexampleChannel0000001")
        self.assertEqual(call["params"]["order"], "date")
        self.assertEqual(call["params"]["maxResults"], 10)
        self.assertEqual(call["timeout"].timeout, 4.0)
        run({"api_key": API_KEY}, channel_id="bad id&x=1", order="viewCount")
        params = FakeClient.calls[1]["params"]
        self.assertNotIn("channelId", params)
        self.assertEqual(params["order"], "relevance")

    def test_parses_videos_and_skips_channels(self):
        data = json.loads(run({"api_key": API_KEY}).result)
        self.assertEqual(data["query"], "lofi para estudiar")
        self.assertEqual(
            data["results"],
            [
                {
                    "id": "a-B_9cDeFgH",
                    "title": "Lo-fi & chill para estudiar '24/7'",
                    "channel": "Café & Beats",
                    "channel_id": "UCexampleChannel0000001",
                },
                {
                    "id": "Zz9_-8yY7xX",
                    "title": "Receta de arepas",
                    "channel": "Cocina Fácil",
                    "channel_id": "UCexampleChannel0000003",
                },
            ],
        )

    def test_no_results(self):
        FakeClient.response = FakeResponse(200, EMPTY_RESPONSE)
        self.assertEqual(run({"api_key": API_KEY}, query=" xyz ").result, 'No YouTube videos found for "xyz".')

    def test_missing_key_or_query_makes_no_request(self):
        self.assertIn("No YouTube API key", run({}).result)
        self.assertIn("No YouTube API key", run({"api_key": "  "}).result)
        self.assertEqual(run({"api_key": API_KEY}, query="  ").result, "Say what video to search for.")
        self.assertEqual(asyncio.run(plugin.search_youtube(types.SimpleNamespace(config={}), query="x")).action, "REQLLM")
        self.assertEqual(FakeClient.calls, [])

    def test_quota_and_bad_key_are_explained(self):
        FakeClient.response = FakeResponse(403, QUOTA_RESPONSE)
        self.assertIn("quota is used up", run({"api_key": API_KEY}).result)
        FakeClient.response = FakeResponse(400, BAD_KEY_RESPONSE)
        self.assertIn("refused the server's API key", run({"api_key": API_KEY}).result)
        FakeClient.response = FakeResponse(500, {"error": {"code": 500, "errors": []}})
        self.assertEqual(run({"api_key": API_KEY}).result, "YouTube search failed (HTTP 500); try again later.")

    def test_network_errors_and_bad_json_do_not_raise(self):
        FakeClient.error = ConnectTimeout("timed out")
        self.assertEqual(run({"api_key": API_KEY}).result, "YouTube did not answer; try again in a moment.")
        FakeClient.error = None
        FakeClient.response = FakeResponse(200, ValueError("not json"))
        self.assertEqual(run({"api_key": API_KEY}).result, "YouTube did not answer; try again in a moment.")

    def test_logs_never_carry_the_key_or_the_query(self):
        run({"api_key": API_KEY})
        FakeClient.response = FakeResponse(403, QUOTA_RESPONSE)
        run({"api_key": API_KEY})
        text = " ".join(message for _, message in LOGGER.records)
        self.assertNotIn(API_KEY, text)
        self.assertNotIn("lofi", text)
        self.assertIn("YouTube search: 2 result(s)", text)


if __name__ == "__main__":
    unittest.main()
