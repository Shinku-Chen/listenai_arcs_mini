#!/usr/bin/env python3
"""Local ListenAI streaming proxy. See README.md for device setup and controls."""
import argparse
import asyncio
import base64
import json
import logging
import math
import secrets
import time
from collections import OrderedDict
from dataclasses import dataclass
from pathlib import PurePosixPath

import aiohttp
from aiohttp import web, WSMsgType
from multidict import CIMultiDict
from yarl import URL

LOG = logging.getLogger("stream_proxy")
KINDS = ("audio", "text", "ws", "uplink")
HOP = {"host", "connection", "keep-alive", "transfer-encoding", "te",
       "trailer", "upgrade", "proxy-authorization", "proxy-authenticate"}


def headers_without_hop(headers, websocket=False):
    excluded = HOP | {s.strip().lower() for s in headers.get("Connection", "").split(",")}
    return CIMultiDict((k, v) for k, v in headers.items()
                      if k.lower() not in excluded and
                      not (websocket and k.lower().startswith("sec-websocket-")))


@dataclass
class Profile:
    rate: float = 0
    pause_until: float = 0
    stall_after: int = 0
    stall_for: float = 0
    stall_rate: float = 0


class Pacer:
    """One per response: bounded pacing; profiles remain live during transfers."""
    def __init__(self, profile):
        self.profile = profile
        self.sent = 0
        self.stalled = False
        self.stall_until = 0

    async def wait(self, size):
        p = self.profile
        if not self.stalled and p.stall_for and self.sent >= p.stall_after:
            self.stalled = True
            self.stall_until = time.monotonic() + p.stall_for
            LOG.info("injected stall after=%d seconds=%.3f rate=%.1f",
                     self.sent, p.stall_for, p.stall_rate)
        remaining = size
        last = time.monotonic()
        while True:
            now = time.monotonic()
            in_stall = self.stall_until > now
            paused = (p.pause_until > now) or (in_stall and not p.stall_rate)
            active_rate = p.stall_rate if (in_stall and p.stall_rate) else p.rate
            if not paused:
                if not active_rate:
                    break
                remaining -= (now - last) * active_rate
                if remaining <= 0:
                    break
            last = now
            await asyncio.sleep(0.02)
        self.sent += size


class Proxy:
    def __init__(self, upstream, public_url):
        self.upstream = upstream.rstrip("/")
        self.public_url = public_url.rstrip("/")
        self.profiles = {kind: Profile() for kind in KINDS}
        self.urls = OrderedDict()
        self.reverse = {}
        self.session = None
        self.sockets = set()
        self.active = {}

    def register(self, url, kind):
        if not isinstance(url, str):
            return url
        parsed = URL(url, encoded=True)
        if parsed.scheme not in ("http", "https") or not parsed.host:
            return url
        key = (kind, url)
        token = self.reverse.get(key)
        if token is None:
            # Keep the suffix: the firmware selects its MP3 prefetch path with it.
            suffix = PurePosixPath(parsed.path).suffix
            if len(suffix) > 8 or not suffix[1:].isalnum():
                suffix = ""
            token = secrets.token_hex(12) + suffix
            self.urls[token] = key
            self.reverse[key] = token
            if len(self.urls) > 2048:
                _, evicted = self.urls.popitem(last=False)
                self.reverse.pop(evicted, None)
        self.urls.move_to_end(token)
        return f"{self.public_url}/stream/{kind}/{token}"

    def rewrite(self, payload):
        try:
            obj = json.loads(payload)
        except (ValueError, UnicodeError):
            return payload
        changed = False

        def walk(node):
            nonlocal changed
            if isinstance(node, list):
                for item in node:
                    walk(item)
            elif isinstance(node, dict):
                if node.get("sub") == "tts" and isinstance(node.get("content"), str):
                    try:
                        old = base64.b64decode(node["content"], validate=True).decode()
                        new = self.register(old, "audio")
                        if old != new:
                            node["content"] = base64.b64encode(new.encode()).decode()
                            changed = True
                    except (ValueError, UnicodeError):
                        pass
                if node.get("type") == "TTS" and isinstance(node.get("url"), str):
                    old = node["url"]
                    node["url"] = self.register(old, "audio")
                    changed |= old != node["url"]
                if node.get("nlp_origin") == "reply_text" and isinstance(node.get("nlp"), dict):
                    nlp = node["nlp"]
                    old = nlp.get("stream_url")
                    if isinstance(old, str):
                        nlp["stream_url"] = self.register(old, "text")
                        changed |= old != nlp["stream_url"]
                for item in node.values():
                    walk(item)
        walk(obj)
        return json.dumps(obj, ensure_ascii=False, separators=(",", ":")) if changed else payload

    async def lifecycle(self, app):
        self.session = aiohttp.ClientSession(
            auto_decompress=False, cookie_jar=aiohttp.DummyCookieJar(),
            timeout=aiohttp.ClientTimeout(total=None, sock_connect=15, sock_read=None),
            read_bufsize=8192, skip_auto_headers={"Accept-Encoding", "User-Agent"})
        yield
        await asyncio.gather(*(ws.close() for ws in list(self.sockets)), return_exceptions=True)
        await self.session.close()

    def app(self):
        app = web.Application(client_max_size=1024 * 1024)
        app.cleanup_ctx.append(self.lifecycle)
        app.router.add_post("/v1/auth/tokens", self.auth)
        app.router.add_get("/v1/interaction", self.websocket)
        app.router.add_get("/stream/{kind}/{token}", self.stream)
        return app

    def control_app(self):
        app = web.Application(client_max_size=4096)
        app.router.add_get("/state", self.state)
        app.router.add_post("/control/{kind}", self.control)
        return app

    async def state(self, request):
        now = time.monotonic()
        return web.json_response({"profiles": {k: {
            "rate": p.rate, "pause_remaining": max(0, p.pause_until - now),
            "stall_after": p.stall_after, "stall_for": p.stall_for, "stall_rate": p.stall_rate
        } for k, p in self.profiles.items()}, "active": list(self.active.values()),
            "mapped_urls": len(self.urls)})

    async def control(self, request):
        kind = request.match_info["kind"]
        if kind not in (*KINDS, "all"):
            raise web.HTTPBadRequest(text="kind must be audio, text, ws, uplink or all")
        try:
            values = await request.json()
            if not isinstance(values, dict) or not values.keys() <= {"rate", "pause", "stall_after", "stall_for", "stall_rate"}:
                raise ValueError()
            for key, value in values.items():
                if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0:
                    raise ValueError()
                if key == "stall_after" and int(value) != value:
                    raise ValueError()
        except (ValueError, TypeError):
            raise web.HTTPBadRequest(text="expected nonnegative finite numeric controls")
        for name in KINDS if kind == "all" else (kind,):
            p = self.profiles[name]
            for key, value in values.items():
                if key == "pause":
                    p.pause_until = time.monotonic() + value
                else:
                    setattr(p, key, value)
        LOG.info("control kind=%s %s", kind, values)
        return await self.state(request)

    async def auth(self, request):
        try:
            async with self.session.post(URL(self.upstream + request.raw_path, encoded=True),
                                         headers=headers_without_hop(request.headers),
                                         data=await request.read(), allow_redirects=False) as upstream:
                body = await upstream.read()
                LOG.info("auth status=%d", upstream.status)
                return web.Response(status=upstream.status, headers=headers_without_hop(upstream.headers), body=body)
        except aiohttp.ClientError as exc:
            LOG.warning("auth failed: %s", type(exc).__name__)
            raise web.HTTPBadGateway(text="upstream authentication unavailable")

    async def stream(self, request):
        token, kind = request.match_info["token"], request.match_info["kind"]
        entry = self.urls.get(token)
        if entry is None or entry[0] != kind:
            raise web.HTTPNotFound(text="URL mapping expired; start a new conversation")
        _, url = entry
        transfer = secrets.token_hex(4)
        stats = {"id": transfer, "kind": kind, "received": 0, "sent": 0}
        self.active[transfer] = stats
        started = time.monotonic()
        response = None
        pacer = Pacer(self.profiles[kind])
        LOG.info("stream start id=%s kind=%s host=%s", transfer, kind, URL(url).host)
        try:
            async with self.session.request(request.method, URL(url, encoded=True),
                                            headers=headers_without_hop(request.headers),
                                            allow_redirects=True) as upstream:
                response = web.StreamResponse(status=upstream.status,
                                              headers=headers_without_hop(upstream.headers))
                await response.prepare(request)
                async for chunk in upstream.content.iter_chunked(1024):
                    stats["received"] += len(chunk)
                    await pacer.wait(len(chunk))
                    await response.write(chunk)
                    stats["sent"] += len(chunk)
                await response.write_eof()
                return response
        except (aiohttp.ClientError, ConnectionError, asyncio.CancelledError) as exc:
            LOG.info("stream interrupted id=%s reason=%s", transfer, type(exc).__name__)
            if response is None or not response.prepared:
                raise web.HTTPBadGateway(text="upstream stream unavailable") from exc
            # Never turn a truncated upstream body into a successful chunked EOF.
            if request.transport:
                request.transport.abort()
            if isinstance(exc, asyncio.CancelledError):
                raise
            return response
        finally:
            self.active.pop(transfer, None)
            LOG.info("stream end id=%s received=%d sent=%d elapsed=%.3f", transfer,
                     stats["received"], stats["sent"], time.monotonic() - started)

    async def websocket(self, request):
        target = URL(self.upstream + request.raw_path, encoded=True)
        target = target.with_scheme("wss" if target.scheme == "https" else "ws")
        try:
            upstream = await self.session.ws_connect(target, autoping=False, autoclose=False,
                compress=0, headers=headers_without_hop(request.headers, websocket=True))
        except aiohttp.ClientError as exc:
            LOG.warning("ws connect failed: %s", type(exc).__name__)
            raise web.HTTPBadGateway(text="upstream websocket unavailable")
        downstream = web.WebSocketResponse(autoping=False, autoclose=False, compress=False)
        tasks = []
        try:
            await downstream.prepare(request)
            self.sockets.update((upstream, downstream))
            LOG.info("ws connected")

            async def bridge(source, destination, downlink):
                kind = "ws" if downlink else "uplink"
                pacer = Pacer(self.profiles[kind])
                transfer = secrets.token_hex(4)
                stats = {"id": transfer, "kind": kind, "received": 0, "sent": 0,
                         "messages": 0, "pending_type": None}
                self.active[transfer] = stats
                try:
                    while True:
                        msg = await source.receive()
                        if msg.type in (WSMsgType.CLOSE, WSMsgType.CLOSED, WSMsgType.ERROR):
                            if msg.type == WSMsgType.CLOSE:
                                await destination.close(code=msg.data, message=(msg.extra or "").encode())
                            break
                        data = msg.data
                        if downlink and msg.type == WSMsgType.TEXT:
                            data = self.rewrite(data)
                        size = len(data.encode() if isinstance(data, str) else data)
                        stats["received"] += size
                        stats["pending_type"] = msg.type.name
                        await pacer.wait(size)
                        if msg.type == WSMsgType.TEXT:
                            await destination.send_str(data)
                        elif msg.type == WSMsgType.BINARY:
                            await destination.send_bytes(data)
                        elif msg.type == WSMsgType.PING:
                            await destination.ping(data)
                        elif msg.type == WSMsgType.PONG:
                            await destination.pong(data)
                        stats["sent"] += size
                        stats["messages"] += 1
                        stats["pending_type"] = None
                finally:
                    self.active.pop(transfer, None)
                    LOG.info("ws bridge end kind=%s received=%d sent=%d messages=%d", kind,
                             stats["received"], stats["sent"], stats["messages"])

            tasks = [asyncio.create_task(bridge(upstream, downstream, True)),
                     asyncio.create_task(bridge(downstream, upstream, False))]
            done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
            for task in done:
                task.result()
        except (aiohttp.ClientError, ConnectionError) as exc:
            LOG.info("ws interrupted: %s", type(exc).__name__)
        finally:
            for task in tasks:
                task.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)
            await asyncio.gather(upstream.close(), downstream.close(), return_exceptions=True)
            self.sockets.difference_update((upstream, downstream))
            LOG.info("ws disconnected")
        return downstream


def origin(value):
    u = URL(value)
    if u.scheme not in ("http", "https") or not u.host or u.user or u.query_string or u.fragment or u.path != "/":
        raise argparse.ArgumentTypeError("expected an HTTP(S) origin without path or credentials")
    return value.rstrip("/")


async def main_async(args):
    if args.command in ("control", "status"):
        async with aiohttp.ClientSession() as session:
            url = f"http://127.0.0.1:{args.control_port}"
            if args.command == "status":
                response = await session.get(url + "/state")
            else:
                values = {k: getattr(args, k) for k in ("rate", "pause", "stall_after", "stall_for", "stall_rate")
                          if getattr(args, k) is not None}
                response = await session.post(url + "/control/" + args.kind, json=values)
            async with response:
                response.raise_for_status()
                print(json.dumps(await response.json(), indent=2))
        return
    if URL(args.public_url).scheme != "http":
        raise ValueError("device-facing public URL must be http; this listener does not terminate TLS")
    proxy = Proxy(args.upstream, args.public_url)
    runners = []
    try:
        for app, host, port in ((proxy.app(), args.bind, args.port),
                                (proxy.control_app(), "127.0.0.1", args.control_port)):
            runner = web.AppRunner(app, access_log=None, handler_cancellation=True)
            runners.append(runner)
            await runner.setup()
            await web.TCPSite(runner, host, port).start()
        LOG.info("ready public=%s upstream=%s control=127.0.0.1:%d", args.public_url, args.upstream, args.control_port)
        await asyncio.Event().wait()
    finally:
        for runner in reversed(runners):
            await runner.cleanup()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    serve = commands.add_parser("serve")
    serve.add_argument("--bind", default="0.0.0.0")
    serve.add_argument("--port", type=int, default=8080)
    serve.add_argument("--public-url", type=origin, required=True)
    serve.add_argument("--upstream", type=origin, default="http://api.listenai.com")
    control = commands.add_parser("control")
    control.add_argument("kind", choices=(*KINDS, "all"))
    for option in ("rate", "pause", "stall-after", "stall-for", "stall-rate"):
        control.add_argument("--" + option, type=float)
    status = commands.add_parser("status")
    for command in (serve, control, status):
        command.add_argument("--control-port", type=int, default=8081)
    args = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    try:
        asyncio.run(main_async(args))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
