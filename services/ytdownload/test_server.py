import unittest

from server import RequestError, attachment, ffmpeg_args, formats_for, resolutions, source_url


class DownloaderTest(unittest.TestCase):
    def test_accepts_video_pages_only(self):
        for url in (
            "https://youtu.be/aqz-KE-bpKQ?t=10",
            "https://www.youtube.com/watch?v=aqz-KE-bpKQ&list=PLdemo",
            "https://x.com/clip/status/123/video/1",
            "https://twitter.com/i/web/status/123",
            "https://www.twitch.tv/user/clip/SomeClip",
            "https://www.twitch.tv/videos/123",
        ):
            with self.subTest(url=url):
                self.assertEqual(source_url(url), url)
        for url in (
            "https://www.youtube.com/playlist?list=PLdemo",
            "https://x.com@127.0.0.1/user/status/123",
            "https://x.com.example.test/user/status/123",
            "https://www.twitch.tv/user",
            "file:///etc/passwd",
        ):
            with self.subTest(url=url):
                with self.assertRaises(RequestError):
                    source_url(url)

    def test_1080p_video_uses_separate_audio_when_needed(self):
        formats = formats_for({"formats": [
            {"url": "https://r1.googlevideo.com/video", "vcodec": "avc1", "acodec": "none", "height": 1080},
            {"url": "https://r1.googlevideo.com/audio", "vcodec": "none", "acodec": "mp4a"},
            {"url": "https://r1.googlevideo.com/high", "vcodec": "avc1", "acodec": "none", "height": 2160},
            {"url": "https://127.0.0.1/video", "vcodec": "avc1", "height": 720},
        ]})
        self.assertEqual(resolutions(formats), [1080])
        command = ffmpeg_args(formats, "mp4", 1080)
        self.assertIn("0:v:0", command)
        self.assertIn("1:a:0", command)
        self.assertIn("+empty_moov+frag_keyframe+default_base_moof", command)
        self.assertEqual(command[-1], "pipe:1")

    def test_social_video_with_unspecified_codecs_keeps_audio(self):
        formats = formats_for({"formats": [{"url": "https://video.twimg.com/video", "height": 720}]})
        self.assertEqual(resolutions(formats), [720])
        self.assertIn("0:a:0?", ffmpeg_args(formats, "mp4", 720))
        mp3 = ffmpeg_args(formats, "mp3", 0)
        self.assertIn("libmp3lame", mp3)
        self.assertIn("0:a:0", mp3)
        self.assertEqual(mp3[-1], "pipe:1")

    def test_title_cannot_create_a_header_or_a_path(self):
        result = attachment("Żółć\r\n/\\cut", "mp4")
        self.assertNotIn("\n", result)
        self.assertNotIn("/", result)
        self.assertTrue(result.endswith(".mp4"))
        self.assertIn("%C5%BB", result)


if __name__ == "__main__":
    unittest.main()
