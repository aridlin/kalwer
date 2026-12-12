# Kalwer video download service

This service reuses the locally installed MeTube container image for yt-dlp, FFmpeg and Python. It starts a separate container with no access to the MeTube queue, config or downloads. Files stream from FFmpeg to the client using HTTP chunked transfer. The service has a read-only filesystem and a small temporary mount for extractor state. The browser saves the result on the requesting device.

## Deploy on ProLiant

1. Copy this directory to the ProLiant, for example to `~/kalwer-ytdownload`. Run the following in that directory using an account that can run Docker.

   ```sh
   ./deploy.sh
   ```

   The script checks the installed MeTube image for its extractor and encoders. Set
   `METUBE_CONTAINER` or `YTDOWNLOAD_HOST_PORT` to override the defaults. The default
   loopback port is 8079. Keep the SQLite database under `state/` when replacing
   the service files. Set `YTDOWNLOAD_STATE_DIR` to use a separate persistent directory.

2. Add `Caddyfile.fragment` to the existing HTTPS site block. Validate the
   configuration before reloading. The proxy must overwrite the client address
   header itself. Firewall or bind the backend so that it cannot be reached
   directly by public clients. If an ingress relay hides visitors’ individual addresses, set
   `YTDOWNLOAD_SHARED_PROXY_IPS` to the space-separated addresses of those relays.
   These visitors use the cookie and global quotas. The health path returns `kalwer-ytdownload-v1`.

3. Open `/ytdownload [URL]` in Kalwer. Pasting a link into the command prefills the
   picker. Kalwer opens the same service through its native popup and saves the file locally.
   The browser picker is available directly. Visitors use either interface without an account. A signed browser cookie preserves
   the visitor ID. The first 20 browser IDs whose format check succeeds keep higher quotas.
   Direct connections also limit this offer to one browser per network.

| Rolling hour | Regular visitor | First 20 | All visitors combined |
| --- | ---: | ---: | ---: |
| Downloads | 4 | 40 | 80 |
| Format checks | 20 | 120 | 240 |

Direct connections also have a shared network quota to limit repeated cookie
resets. SQLite stores the signing key, founding browser IDs, pseudonymous
network keys and quota timestamps. It stores no submitted URLs or media files.

4. Verify a public YouTube video at 1080p with sound, YouTube MP3, an ordinary X video post and a Twitch clip from the browser. Confirm playback from the file actually saved on the client and confirm the existing MeTube queue and library are untouched.

The service accepts individual public video URLs, X posts, and Twitch clip or VOD links. There are two processing slots, and downloads end when the connection closes or after one hour. Re-run deployment to adopt the image of a newly updated MeTube container. Remove just this service with `docker rm -f kalwer-ytdownload` if needed.
