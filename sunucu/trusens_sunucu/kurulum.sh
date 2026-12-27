#!/bin/bash
# Trusens sunucusunu kurar ya da gunceller (tekrar calistirmak guvenlidir, veriler korunur).
#   sudo bash kurulum.sh
# Node-RED ve Mosquitto'ya dokunmaz. 8080 ev agina, 8091 (/api) yalniz Keenetic yonlendiricisine (192.168.1.1) aciktir.
# 8092: internetteki cihazlar, yalniz imzali istekler (Keenetic'te TCP 8092 yonlendirilir).
set -euo pipefail
hata() { echo; echo "HATA: $*" >&2; exit 1; }
[ "$(id -u)" = 0 ] || hata "basina sudo yazin: sudo bash kurulum.sh"
SRC=$(cd "$(dirname "$0")" && pwd)
DST=/opt/trusens

command -v docker >/dev/null || hata "docker bulunamadi"
docker compose version >/dev/null 2>&1 || hata "docker compose eklentisi yok (docker-compose-v2 ya da docker-compose-plugin paketi)"
if [ ! -e /etc/nginx/conf.d/trusens-yerel.conf ] && ss -Hltn 'sport = :8080' | grep -q .; then
    hata "8080 portunu baska bir program kullaniyor"
fi

echo "== 1/3 nginx"
if ! command -v nginx >/dev/null || ! command -v curl >/dev/null; then
    apt-get update -q
    DEBIAN_FRONTEND=noninteractive apt-get install -y -q nginx curl
fi

echo "== 2/3 Trusens API"
mkdir -p "$DST/data"
cp -r "$SRC/app" "$SRC/Dockerfile" "$SRC/.dockerignore" "$SRC/requirements.txt" "$SRC/compose.yaml" "$SRC/nginx" "$DST/"
if [ -f "$SRC/ota_pub.pem" ]; then cp "$SRC/ota_pub.pem" "$DST/data/"; fi
chown -R 10001:10001 "$DST/data"
cd "$DST"
docker compose up -d --build

echo "== 3/3 nginx ayari"
cp nginx/trusens-yerel.conf nginx/trusens-genel.conf nginx/trusens-cihaz.conf /etc/nginx/conf.d/
nginx -t
systemctl enable nginx >/dev/null 2>&1 || true
systemctl restart nginx
if command -v ufw >/dev/null && ufw status | grep -q '^Status: active'; then
    ufw allow from 192.168.0.0/16 to any port 8080 proto tcp
    ufw allow from 192.168.1.1 to any port 8091 proto tcp
    ufw allow 8092/tcp
fi

for i in $(seq 30); do
    if curl -fs http://127.0.0.1:8080/trusens/canli.json >/dev/null; then
        echo; echo "TAMAM. Tarayicida acin: http://$(hostname -I | cut -d' ' -f1):8080/trusens/canli"
        [ -f "$DST/data/ota_pub.pem" ] || echo "Not: ota_pub.pem yok; yayin yuklemek icin sonra eklenecek."
        exit 0
    fi
    sleep 1
done
docker compose logs --tail 30
hata "API cevap vermiyor, yukaridaki kayitlari paylasin"
