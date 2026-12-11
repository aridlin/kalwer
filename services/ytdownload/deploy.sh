#!/bin/sh
set -eu

cd "$(dirname "$0")"
service_dir=$(pwd -P)
metube=${METUBE_CONTAINER:-metube}
name=kalwer-ytdownload
port=${YTDOWNLOAD_HOST_PORT:-8079}
password_file=$service_dir/.password
image=$(docker inspect --type container --format '{{.Image}}' "$metube")

if [ ! -s "$password_file" ]; then
    (umask 077; python3 -c 'import secrets; print(secrets.token_urlsafe(36))' > "$password_file")
fi
chmod 600 "$password_file"

# Use the exact image already installed for MeTube. No MeTube mount is shared.
docker run --rm --entrypoint /bin/sh "$image" -ec \
    'python3 --version
     yt-dlp --version
     ffmpeg -hide_banner -encoders 2>/dev/null | grep -q libmp3lame
     ffmpeg -hide_banner -encoders 2>/dev/null | grep -q libx264
     python3 -c "import yt_dlp_ejs"
     deno --version'

if docker container inspect "$name" >/dev/null 2>&1; then
    docker stop "$name" >/dev/null
    docker rm "$name" >/dev/null
fi

docker run -d --name "$name" --restart unless-stopped --init \
    --no-healthcheck --read-only --cap-drop ALL --security-opt no-new-privileges \
    --user "$(id -u):$(id -g)" -p "127.0.0.1:$port:8079" \
    --tmpfs /tmp:rw,noexec,nosuid,nodev,size=32m,mode=1777 \
    --tmpfs /downloads:ro,noexec,nosuid,nodev,size=64k \
    --mount "type=bind,src=$service_dir,dst=/service,readonly" \
    -e HOME=/tmp -e XDG_CONFIG_HOME=/tmp -e PYTHONDONTWRITEBYTECODE=1 \
    -e YTDOWNLOAD_BIND=0.0.0.0 -e YTDOWNLOAD_PORT=8079 \
    -e YTDOWNLOAD_PASSWORD_FILE=/service/.password \
    --entrypoint python3 "$image" /service/server.py

for attempt in 1 2 3 4 5; do
    if curl --fail --silent "http://127.0.0.1:$port/health"; then
        printf 'Listening on loopback port %s. Sign-in user: kalwer. Password file: %s\n' "$port" "$password_file"
        exit 0
    fi
    sleep 1
done
docker logs --tail 20 "$name" >&2
exit 1
