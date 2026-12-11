# Kalwer video download service

This service reuses the locally installed MeTube container image for yt-dlp, FFmpeg and Python. It starts a separate container with no access to the MeTube queue, config or downloads. Files stream from FFmpeg to the client using HTTP chunked transfer. The service has a read-only filesystem and a small temporary mount for extractor state. The browser saves the result on the requesting device.

## Deploy on ProLiant

1. Copy this directory to the ProLiant, for example to `~/kalwer-ytdownload`. Run the following in that directory using an account that can run Docker.

   ```sh
   ./deploy.sh
   ```

   It inspects the existing `metube` container for its image and checks yt-dlp, Deno, the YouTube challenge scripts and the FFmpeg encoders before starting the separate `kalwer-ytdownload` container. Set `METUBE_CONTAINER` if the installation uses a different container name. Set `YTDOWNLOAD_HOST_PORT` to change the default loopback port `8079`. The username is `kalwer`. The generated password lives in `.password` alongside the deploy script and is reused across deployments.

2. Add the included `Caddyfile.fragment` to the existing `https://prol.aridlin.pl` Caddy site block and validate the resulting configuration before reloading. The default route is `https://prol.aridlin.pl/ytdownload/`. The health route returns `kalwer-ytdownload-v1`; the picker and downloads require Basic authentication. If the proxy itself runs in Docker, arrange access to the host loopback through the existing proxy topology. Keep Basic authentication headers flowing to the service, disable response buffering and disk caching, and preserve streaming timeouts of at least one minute. Use the site root or strip the configured URL prefix before forwarding. Confirm the route is reachable from each Kalwer device. For a desktop-only smoke test an SSH loopback tunnel can be used in place of HTTPS.

3. Open `/ytdownload [URL]` in Kalwer. If a custom route is needed, set it per device with `/ytdownload-server <HTTPS URL>`. Open the picker and sign in when the browser prompts. Entering a URL in the command prefills the download picker.

4. Verify a public YouTube video at 1080p with sound, YouTube MP3, an ordinary X video post and a Twitch clip from the browser. Confirm playback from the file actually saved on the client and confirm the existing MeTube queue and library are untouched.

The service accepts individual public video URLs, X posts, and Twitch clip or VOD links. There are two processing slots, and downloads end when the connection closes or after one hour. Re-run deployment to adopt the image of a newly updated MeTube container. Remove just this service with `docker rm -f kalwer-ytdownload` if needed.
