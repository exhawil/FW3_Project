#!/bin/bash
set -euo pipefail
cd /opt/fw3-updates
install -d -m 700 keys tls
install -d -m 755 public
umask 077
install -d -m 700 grants reports
[[ -f keys/admin.key ]] || openssl rand -out keys/admin.key 32
g++ -std=c++17 -O2 -Wall -Wextra announce.cpp -o announce
g++ -std=c++20 -O2 -Wall -Wextra ingest.cpp -lcrypto -o ingest.new
mv ingest.new ingest
install -m 644 fw3-publish.socket fw3-publish@.service /etc/systemd/system/
systemctl daemon-reload
systemctl enable --now fw3-publish.socket
if [[ ! -e keys/release.key && ! -e keys/release.crt ]]; then
    openssl req -new -x509 -newkey rsa:3072 -nodes -sha256 -days 3650 -subj '/CN=FW3 LAN Releases' \
        -addext basicConstraints=critical,CA:FALSE -addext keyUsage=critical,digitalSignature \
        -addext extendedKeyUsage=codeSigning -keyout keys/release.key -out keys/release.crt
fi
if [[ ! -e tls/tls.key && ! -e tls/tls.crt ]]; then
    openssl req -new -x509 -newkey rsa:2048 -nodes -sha256 -days 1825 -subj '/CN=192.168.1.153' \
        -addext subjectAltName=IP:192.168.1.153 -addext extendedKeyUsage=serverAuth \
        -keyout tls/tls.key -out tls/tls.crt
fi
for cert in keys/release.crt tls/tls.crt; do
    openssl x509 -in "$cert" -outform DER | sha256sum
done
docker compose up -d
docker compose exec -T fw3-updates nginx -t
