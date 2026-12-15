#!/usr/bin/env python3
"""Kalwer download picker. Media only passes through pipes."""
import hmac
import html
import json
import os
from pathlib import Path
import re
import secrets
import selectors
import socket
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, quote, urlsplit

from limits import Access

ROOT = Path(__file__).resolve().parent
SLOTS = threading.BoundedSemaphore(2)
MAX_HEIGHT = 1080
STREAM_TIMEOUT = 3600
MEDIA_DOMAINS = ("googlevideo.com", "youtube.com", "youtu.be", "twimg.com",
                 "twitch.tv", "twitchcdn.net", "jtvnw.net", "ttvnw.net", "cloudfront.net")
YT_DLP = os.environ.get("YTDOWNLOAD_EXTRACTOR", "yt-dlp")
FFMPEG = os.environ.get("YTDOWNLOAD_FFMPEG", "ffmpeg")
EXTRACTORS = "youtube,twitter,twitter:broadcast,twitter:amplify,twitch:clips,twitch:vod"


class RequestError(Exception):
    def __init__(self, message, status=400):
        super().__init__(message)
        self.status = status


def source_url(value):
    try:
        url = urlsplit(value)
        host = url.hostname
    except ValueError:
        host = None
    if not host or url.scheme not in ("https", "http") or url.netloc.lower() != host:
        raise RequestError("Paste a YouTube video, X post, or Twitch clip or VOD link.")
    path = url.path
    if host in ("youtube.com", "www.youtube.com", "m.youtube.com") and (
        (path == "/watch" and re.fullmatch(r"[\w-]{11}", parse_qs(url.query).get("v", [""])[0], re.ASCII))
        or re.fullmatch(r"/shorts/[\w-]{11}/?", path, re.ASCII)
    ):
        return url.geturl()
    if host == "youtu.be" and re.fullmatch(r"/[\w-]{11}/?", path, re.ASCII):
        return url.geturl()
    if host in ("x.com", "www.x.com", "twitter.com", "www.twitter.com", "mobile.twitter.com") and re.fullmatch(
        r"/(?:[\w]+|i/web)/status/[0-9]+(?:/video/[0-9]+)?/?", path, re.ASCII
    ):
        return url.geturl()
    if ((host == "clips.twitch.tv" and re.fullmatch(r"/[\w-]+/?", path, re.ASCII))
        or (host in ("www.twitch.tv", "twitch.tv", "m.twitch.tv")
            and re.fullmatch(r"/(?:videos/[0-9]+|[\w]+/clip/[\w-]+)/?", path, re.ASCII))):
        return url.geturl()
    raise RequestError("Paste a YouTube video, X post, or Twitch clip or VOD link.")


def inspect_media(url):
    try:
        result = subprocess.run(
            [YT_DLP, "--ignore-config", "--no-cache-dir", "--socket-timeout", "12",
             "--extractor-retries", "1", "--no-playlist", "--playlist-items", "1",
             "--use-extractors", EXTRACTORS, "--skip-download", "--dump-json", "--", url],
            capture_output=True, timeout=55, check=True,
        )
        info = json.loads(result.stdout.splitlines()[0])
    except subprocess.TimeoutExpired as exc:
        raise RequestError("The video site took too long to respond.", 504) from exc
    except (OSError, subprocess.CalledProcessError, ValueError, IndexError) as exc:
        raise RequestError("Could not read this video. Check that the post is public and try again.", 422) from exc
    if info.get("live_status") in ("is_live", "is_upcoming"):
        raise RequestError("Try again once the recording is available.", 422)
    return info


def usable_format(fmt):
    try:
        source = urlsplit(fmt.get("url") or "")
        return (source.scheme == "https" and source.port in (None, 443) and not source.username
                and any(source.hostname == domain or (source.hostname or "").endswith("." + domain)
                        for domain in MEDIA_DOMAINS))
    except ValueError:
        return False


def formats_for(info):
    formats = []
    for fmt in info.get("formats", []):
        if not usable_format(fmt):
            continue
        # X and Twitch can publish muxed renditions with no codec metadata.
        # Reserve "none" for tracks the extractor explicitly says are missing.
        fmt = dict(fmt)
        fmt["vcodec"] = fmt.get("vcodec") or ("unknown" if fmt.get("height") else "none")
        fmt["acodec"] = fmt.get("acodec") or "unknown"
        formats.append(fmt)
    return formats


def resolutions(formats):
    return sorted({fmt["height"] for fmt in formats
                   if fmt.get("vcodec", "none") != "none"
                   and isinstance(fmt.get("height"), int) and 0 < fmt["height"] <= MAX_HEIGHT},
                  reverse=True)


def ff_input(fmt):
    approved = {"user-agent", "referer", "origin", "accept", "accept-language"}
    headers = "".join(f"{key}: {value}\r\n" for key, value in (fmt.get("http_headers") or {}).items()
                      if key.lower() in approved and "\r" not in value and "\n" not in value)
    args = ["-rw_timeout", "15000000", "-protocol_whitelist", "https,tls,tcp,crypto"]
    host = urlsplit(fmt["url"]).hostname or ""
    if host.endswith(".googlevideo.com") and fmt.get("protocol") == "https":
        # Large unbounded reads can stall after the first few MB.
        args += ["-request_size", "8388608", "-multiple_requests", "1",
                 "-reconnect", "1", "-reconnect_on_network_error", "1",
                 "-reconnect_on_http_error", "5xx", "-reconnect_delay_max", "4",
                 "-reconnect_max_retries", "3"]
    if headers:
        args += ["-headers", headers]
    return args + ["-i", fmt["url"]]


def choose_audio(formats):
    return next((fmt for fmt in reversed(formats)
                 if fmt.get("acodec", "none") != "none" and fmt.get("vcodec", "none") == "none"), None)


def ffmpeg_args(formats, kind, height):
    args = [FFMPEG, "-hide_banner", "-loglevel", "error", "-nostdin"]
    audio = choose_audio(formats)
    if kind == "mp3":
        audio = audio or next((fmt for fmt in reversed(formats) if fmt.get("acodec", "none") != "none"), None)
        if not audio:
            raise RequestError("No audio track is available for this video.", 422)
        return args + ff_input(audio) + ["-map", "0:a:0", "-vn", "-c:a", "libmp3lame",
                                        "-q:a", "2", "-f", "mp3", "pipe:1"]

    videos = [fmt for fmt in formats if fmt.get("height") == height and fmt.get("vcodec", "none") != "none"]
    if not videos:
        raise RequestError("That resolution is unavailable. Check the link again.", 422)
    # Prefer H.264 and an already muxed rendition at the same resolution.
    video = max(reversed(videos), key=lambda fmt: (
        fmt["vcodec"].startswith(("avc", "h264")),
        fmt.get("acodec", "none") != "none",
    ))
    args += ff_input(video)
    video_codec = ["-c:v", "copy"] if video["vcodec"].startswith(("avc", "h264")) else [
        "-c:v", "libx264", "-preset", "veryfast", "-crf", "20", "-pix_fmt", "yuv420p"]
    if video.get("acodec", "none") != "none":
        args += ["-map", "0:v:0", "-map", "0:a:0?"]
        audio = video
    elif audio:
        args += ff_input(audio) + ["-map", "0:v:0", "-map", "1:a:0"]
    else:
        args += ["-map", "0:v:0"]
    audio_codec = ["-c:a", "copy"] if audio and audio.get("acodec", "").startswith(("mp4a", "aac")) else [
        "-c:a", "aac", "-b:a", "192k"]
    return args + video_codec + audio_codec + ["-movflags", "+empty_moov+frag_keyframe+default_base_moof",
                                                 "-f", "mp4", "pipe:1"]


def attachment(title, kind):
    title = re.sub(r'[\x00-\x1f\x7f/\\:*?"<>|]+', " ", title).strip(" .")[:110].strip() or "video"
    return f'attachment; filename="video.{kind}"; filename*=UTF-8\'\'{quote(title, safe="")}.{kind}'


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def setup(self):
        super().setup()
        self.connection.settimeout(90)

    def log_message(self, _format, *args):
        # Do not log requested links, credentials, or media filenames.
        pass

    def start_response(self, code, content_type):
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Content-Security-Policy",
                         "default-src 'none'; script-src 'self'; style-src 'self'; "
                         "connect-src 'self'; form-action 'self'; base-uri 'none'; frame-ancestors 'none'")

    def send_data(self, code, content_type, payload, headers=()):
        self.start_response(code, content_type)
        self.send_header("Content-Length", str(len(payload)))
        for key, value in headers:
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(payload)

    def do_GET(self):
        if self.path == "/health":
            self.send_data(200, "text/plain", b"kalwer-ytdownload-v1\n")
            return
        path = urlsplit(self.path).path
        if path in ("/", "/session"):
            access = self.server.access
            visitor = access.browser(self.headers.get("Cookie"))
            headers = ()
            if not visitor:
                visitor = secrets.token_hex(16)
                headers = (("Set-Cookie", access.cookie(visitor)),)
            token = access.digest("form", visitor)
            if path == "/session":
                self.send_data(200, "application/json", json.dumps({"token": token}).encode(), headers)
            else:
                body = (ROOT / "index.html").read_bytes()
                self.send_data(200, "text/html; charset=utf-8",
                               body.replace(b"{{FORM_TOKEN}}", token.encode()), headers)
            return
        asset = {
            "/app.js": ("app.js", "text/javascript; charset=utf-8"),
            "/style.css": ("style.css", "text/css; charset=utf-8"),
        }.get(path)
        if not asset:
            self.send_data(404, "text/plain", b"Not found.")
            return
        name, content_type = asset
        self.send_data(200, content_type, (ROOT / name).read_bytes())

    def do_POST(self):
        self.close_connection = True
        response = self.path == "/formats"
        json_errors = response or self.headers.get("Accept") == "application/json"
        try:
            if self.path not in ("/formats", "/download"):
                raise RequestError("Not found.", 404)
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 8192 or self.headers.get_content_type() != "application/x-www-form-urlencoded":
                raise RequestError("Invalid request.")
            form = parse_qs(self.rfile.read(length).decode(), max_num_fields=6)
            value = lambda key: form.get(key, [""])[0]
            access = self.server.access
            visitor = access.browser(self.headers.get("Cookie"))
            if not visitor or not hmac.compare_digest(value("token").encode(), access.digest("form", visitor).encode()):
                raise RequestError("Reload the download page and allow its cookie, then try again.", 403)
            client = self.headers.get("X-Kalwer-Client-IP", self.client_address[0])
            network = access.network(client, visitor)
            url = source_url(value("url").strip())
            if not SLOTS.acquire(blocking=False):
                raise RequestError("The downloader is busy. Try again shortly.", 429)
            try:
                wait = access.admit(self.path[1:], visitor, network)
                if wait:
                    minutes = (wait + 59) // 60
                    self.error_page(429, f"Rate limit reached. Try again in about {minutes} min.",
                                    json_errors, (("Retry-After", str(wait)),))
                    return
                info = inspect_media(url)
                formats = formats_for(info)
                title = info.get("title") or "Video"
                if response:
                    data = {"title": title, "heights": resolutions(formats),
                            "audio": any(fmt.get("acodec", "none") != "none" for fmt in formats)}
                    if not data["heights"] and not data["audio"]:
                        raise RequestError("No downloadable formats are available for this video.", 422)
                    access.enroll(visitor, network)
                    self.send_data(200, "application/json", json.dumps(data).encode())
                else:
                    kind, height = value("kind"), value("height")
                    if kind not in ("mp4", "mp3") or (kind == "mp4" and not re.fullmatch(r"[0-9]{1,4}", height)):
                        raise RequestError("Choose MP3 or an available MP4 resolution.")
                    selected = int(height) if kind == "mp4" else 0
                    if selected > MAX_HEIGHT:
                        raise RequestError("Choose a resolution up to 1080p.")
                    args = ffmpeg_args(formats, kind, selected)
                    try:
                        self.stream(args, title, kind, info.get("duration"))
                    except RequestError as error:
                        # Some muxed YouTube renditions fail before the first byte.
                        # Only retry before headers, with independent tracks at the same height.
                        if error.status != 502 or kind != "mp4" or not choose_audio(formats):
                            raise
                        split = [f for f in formats if f["acodec"] == "none" or f["vcodec"] == "none"]
                        if selected not in resolutions(split):
                            raise
                        fallback = ffmpeg_args(split, kind, selected)
                        if fallback == args:
                            raise
                        self.stream(fallback, title, kind, info.get("duration"))
            finally:
                SLOTS.release()
        except (BrokenPipeError, ConnectionResetError, socket.timeout):
            pass
        except (ValueError, UnicodeError):
            self.error_page(400, "Invalid request.", json_errors)
        except RequestError as error:
            self.error_page(error.status, str(error), json_errors)

    def error_page(self, status, message, as_json, headers=()):
        if as_json:
            self.send_data(status, "application/json", json.dumps({"error": message}).encode(), headers)
        else:
            body = (f'<!doctype html><meta charset="utf-8"><title>Video download</title>'
                    f'<link rel="stylesheet" href="style.css"><main><h1>Video download</h1>'
                    f'<p>{html.escape(message)}</p><a href="./">Back to downloader</a></main>')
            self.send_data(status, "text/html; charset=utf-8", body.encode(), headers)

    def stream(self, args, title, kind, duration=None):
        verified = self.headers.get("X-Kalwer-Completion") == "size-v1"
        total = 0
        # Progress shares stderr with no logs so source URLs stay private.
        args = [args[0], "-xerror", "-progress", "pipe:2", *args[1:]]
        args[args.index("-loglevel") + 1] = "quiet"
        elapsed = 0
        pending = b""
        sent = False
        deadline = time.monotonic() + STREAM_TIMEOUT
        try:
            process = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        except OSError as exc:
            raise RequestError("Video conversion is unavailable.", 503) from exc
        with process, selectors.DefaultSelector() as selector:
            try:
                selector.register(process.stdout, selectors.EVENT_READ)
                selector.register(process.stderr, selectors.EVENT_READ)
                last_data = time.monotonic()
                while selector.get_map() and time.monotonic() < min(deadline, last_data + 90):
                    events = selector.select(2)
                    if not events:
                        continue
                    stream = events[0][0].fileobj
                    chunk = os.read(stream.fileno(), 65536)
                    if not chunk:
                        selector.unregister(stream)
                        continue
                    if stream is process.stderr:
                        lines = (pending + chunk).split(b"\n")
                        pending = lines.pop()
                        for line in lines:
                            if line.startswith(b"out_time_us=") and line[12:].isdigit():
                                elapsed = int(line[12:]) / 1_000_000
                        continue
                    last_data = time.monotonic()
                    total += len(chunk)
                    if not sent:
                        self.start_response(200, "video/mp4" if kind == "mp4" else "audio/mpeg")
                        if verified:
                            self.send_header("X-Kalwer-Completion", "size-v1")
                        self.send_header("Transfer-Encoding", "chunked")
                        self.send_header("Connection", "close")
                        self.send_header("Content-Disposition", attachment(title, kind))
                        self.send_header("X-Accel-Buffering", "no")
                        self.end_headers()
                        sent = True
                    self.wfile.write(f"{len(chunk):x}\r\n".encode() + chunk + b"\r\n")
                complete = not duration or elapsed >= duration - min(3, duration * 0.05)
                if sent and not selector.get_map() and process.wait(timeout=2) == 0 and complete:
                    if verified:
                        self.wfile.write(b"8\r\n" + total.to_bytes(8, "big") + b"\r\n")
                    self.wfile.write(b"0\r\n\r\n")
            except subprocess.TimeoutExpired:
                pass
            finally:
                if process.poll() is None:
                    process.kill()
        if not sent:
            raise RequestError("Could not start the download. Check the link and try again.", 502)


def main():
    os.umask(0o077)
    access = Access(os.environ["YTDOWNLOAD_STATE_DB"], os.environ.get("YTDOWNLOAD_SHARED_PROXY_IPS", "").split())
    address = os.environ.get("YTDOWNLOAD_BIND", "127.0.0.1")
    port = int(os.environ.get("YTDOWNLOAD_PORT", "8079"))
    with ThreadingHTTPServer((address, port), Handler) as server:
        server.access = access
        server.serve_forever()


if __name__ == "__main__":
    main()
