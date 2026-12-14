import asyncio
import base64
import json
import time
import unittest

import aiohttp
from aiohttp import web, WSMsgType
from aiohttp.test_utils import TestServer
from yarl import URL

from proxy import Proxy


class ProxyTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.seen = []
        self.body = bytes(range(256)) * 16
        self.pongs = asyncio.Queue()

        async def audio(request):
            self.seen.append((request.raw_path, request.headers.get("Range")))
            if request.headers.get("Range"):
                return web.Response(status=206, body=self.body[10:20],
                                    headers={"Content-Range": "bytes 10-19/4096"})
            return web.Response(body=self.body, content_type="audio/mpeg")

        async def auth(request):
            return web.Response(body=await request.read(),
                                headers={"X-Auth-Seen": request.headers.get("Authorization", "")})

        async def ws(request):
            self.ws_path = request.raw_path
            socket = web.WebSocketResponse(autoping=False)
            await socket.prepare(request)
            url = str(self.upstream.make_url("/audio.mp3")) + "?sig=a%2Fb%2Bc&x=%2520"
            await socket.send_json({"data": [{"sub": "tts", "content": base64.b64encode(url.encode()).decode()},
                {"nlp_origin": "reply_text", "nlp": {"stream_url": url}}]})
            await socket.ping(b"server-ping")
            async for message in socket:
                if message.type == WSMsgType.PONG:
                    await self.pongs.put(message.data)
                elif message.type == WSMsgType.PING:
                    await socket.pong(message.data)
                elif message.type == WSMsgType.TEXT:
                    await socket.send_str(message.data)
                elif message.type == WSMsgType.BINARY:
                    await socket.send_bytes(message.data)
            return socket

        app = web.Application()
        app.router.add_get("/audio.mp3", audio)
        app.router.add_post("/v1/auth/tokens", auth)
        app.router.add_get("/v1/interaction", ws)
        self.upstream = TestServer(app)
        await self.upstream.start_server()
        self.proxy = Proxy(str(self.upstream.make_url("")), "http://placeholder:8080")
        self.server = TestServer(self.proxy.app(), handler_cancellation=True)
        await self.server.start_server()
        self.proxy.public_url = str(self.server.make_url("")).rstrip("/")
        self.control = TestServer(self.proxy.control_app())
        await self.control.start_server()
        self.client = aiohttp.ClientSession(auto_decompress=False)

    async def asyncTearDown(self):
        await self.client.close()
        await self.server.close()
        await self.control.close()
        await self.upstream.close()

    def audio_url(self):
        return self.proxy.register(str(self.upstream.make_url("/audio.mp3")) + "?sig=a%2Fb%2Bc&x=%2520", "audio")

    async def test_audio_bytes_signed_query_and_range(self):
        url = self.audio_url()
        self.assertTrue(url.endswith(".mp3"))
        async with self.client.get(url) as response:
            self.assertEqual(await response.read(), self.body)
        self.assertEqual(self.seen[-1][0], "/audio.mp3?sig=a%2Fb%2Bc&x=%2520")
        async with self.client.get(url, headers={"Range": "bytes=10-19"}) as response:
            self.assertEqual(response.status, 206)
            self.assertEqual(await response.read(), self.body[10:20])
            self.assertEqual(response.headers["Content-Range"], "bytes 10-19/4096")

    async def test_auth_body_and_headers(self):
        async with self.client.post(self.server.make_url("/v1/auth/tokens"), data=b'{"test":1}',
                                    headers={"Authorization": "test-only"}) as response:
            self.assertEqual(await response.read(), b'{"test":1}')
            self.assertEqual(response.headers["X-Auth-Seen"], "test-only")

    async def test_websocket_rewrite_and_true_heartbeat_forwarding(self):
        url = URL(str(self.server.make_url("/v1/interaction")) + "?param=a%2Fb%2Bc", encoded=True)
        async with self.client.ws_connect(url, autoping=False) as ws:
            message = await ws.receive(timeout=2)
            data = json.loads(message.data)["data"]
            audio = base64.b64decode(data[0]["content"]).decode()
            self.assertIn("/stream/audio/", audio)
            self.assertIn("/stream/text/", data[1]["nlp"]["stream_url"])
            self.assertEqual(self.ws_path, "/v1/interaction?param=a%2Fb%2Bc")
            ping = await ws.receive(timeout=2)
            self.assertEqual(ping.type, WSMsgType.PING)
            self.assertTrue(self.pongs.empty())  # Proxy did not answer for the device.
            await ws.pong(ping.data)
            self.assertEqual(await asyncio.wait_for(self.pongs.get(), 2), b"server-ping")
            await ws.ping(b"device-ping")
            pong = await ws.receive(timeout=2)
            self.assertEqual((pong.type, pong.data), (WSMsgType.PONG, b"device-ping"))

    async def test_rate_and_deterministic_stall(self):
        p = self.proxy.profiles["audio"]
        p.rate, p.stall_after, p.stall_for = 8192, 1024, 0.25
        started = time.monotonic()
        async with self.client.get(self.audio_url()) as response:
            self.assertEqual(await response.read(), self.body)
        self.assertGreaterEqual(time.monotonic() - started, 0.70)

    async def test_pause_live_resume_and_other_channels(self):
        p = self.proxy.profiles["audio"]
        p.pause_until = time.monotonic() + 60
        response = await self.client.get(self.audio_url())
        reader = asyncio.create_task(response.read())
        await asyncio.sleep(0.08)
        self.assertFalse(reader.done())
        async with self.client.ws_connect(self.server.make_url("/v1/interaction")) as ws:
            self.assertEqual((await ws.receive(timeout=1)).type, WSMsgType.TEXT)
            await ws.send_str("unchanged")
            self.assertEqual((await ws.receive(timeout=1)).data, "unchanged")
        async with self.client.post(self.control.make_url("/control/audio"), json={"pause": 0}) as control:
            self.assertEqual(control.status, 200)
        self.assertEqual(await asyncio.wait_for(reader, 1), self.body)
        response.close()

    async def test_invalid_control_and_unmapped_url(self):
        async with self.client.post(self.control.make_url("/control/audio"), json={"rate": -1}) as response:
            self.assertEqual(response.status, 400)
        async with self.client.get(self.server.make_url("/stream/audio/not-mapped")) as response:
            self.assertEqual(response.status, 404)
        original = '{ "other_url": "https://example.com/a.mp3" }'
        self.assertEqual(self.proxy.rewrite(original), original)

    async def test_uplink_rate_preserves_audio_and_queues_heartbeat(self):
        self.proxy.profiles["uplink"].rate = 4096
        async with self.client.ws_connect(self.server.make_url("/v1/interaction"), autoping=False) as ws:
            await ws.receive(timeout=1)  # Initial result.
            await ws.receive(timeout=1)  # Server ping.
            started = time.monotonic()
            await ws.send_bytes(self.body)
            await ws.ping(b"behind-audio")
            echo = await ws.receive(timeout=3)
            self.assertEqual((echo.type, echo.data), (WSMsgType.BINARY, self.body))
            self.assertGreaterEqual(time.monotonic() - started, 0.95)
            pong = await ws.receive(timeout=1)
            self.assertEqual((pong.type, pong.data), (WSMsgType.PONG, b"behind-audio"))

    async def test_uplink_pause_keeps_downlink_live_and_resumes_existing_connection(self):
        async with self.client.post(self.control.make_url("/control/uplink"), json={"pause": 60}) as control:
            self.assertEqual(control.status, 200)
        async with self.client.ws_connect(self.server.make_url("/v1/interaction"), autoping=False) as ws:
            self.assertEqual((await ws.receive(timeout=1)).type, WSMsgType.TEXT)
            ping = await ws.receive(timeout=1)
            self.assertEqual(ping.type, WSMsgType.PING)
            await ws.pong(ping.data)
            async with self.client.get(self.audio_url()) as response:
                self.assertEqual(await response.read(), self.body)
            await asyncio.sleep(0.08)
            self.assertTrue(self.pongs.empty())
            stats = next(s for s in self.proxy.active.values() if s["kind"] == "uplink")
            self.assertEqual((stats["sent"], stats["pending_type"]), (0, "PONG"))
            async with self.client.post(self.control.make_url("/control/uplink"), json={"pause": 0}) as control:
                self.assertEqual(control.status, 200)
            self.assertEqual(await asyncio.wait_for(self.pongs.get(), 1), b"server-ping")

    async def test_disconnect_cancels_paused_transfer(self):
        self.proxy.profiles["audio"].pause_until = time.monotonic() + 60
        response = await self.client.get(self.audio_url())
        self.assertEqual(len(self.proxy.active), 1)
        response.close()
        for _ in range(30):
            if not self.proxy.active:
                break
            await asyncio.sleep(0.02)
        self.assertFalse(self.proxy.active)


if __name__ == "__main__":
    unittest.main()
