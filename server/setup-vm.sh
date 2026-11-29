#!/bin/sh
set -eu

if ! command -v docker >/dev/null 2>&1; then
  export DEBIAN_FRONTEND=noninteractive
  sudo -E apt-get update
  sudo -E apt-get install -y ca-certificates curl unzip
  sudo install -m 0755 -d /etc/apt/keyrings
  sudo curl -fsSL https://download.docker.com/linux/ubuntu/gpg -o /etc/apt/keyrings/docker.asc
  sudo chmod a+r /etc/apt/keyrings/docker.asc
  . /etc/os-release
  echo "deb [arch=$(dpkg --print-architecture) signed-by=/etc/apt/keyrings/docker.asc] https://download.docker.com/linux/ubuntu ${UBUNTU_CODENAME:-$VERSION_CODENAME} stable" |
    sudo tee /etc/apt/sources.list.d/docker.list >/dev/null
  sudo -E apt-get update
  sudo -E apt-get install -y docker-ce docker-ce-cli containerd.io docker-buildx-plugin docker-compose-plugin
  sudo usermod -aG docker "$USER"
fi

cd "$(dirname "$0")"
umask 077
mkdir -p data models/vosk

if [ ! -f server.env ]; then
  path_secret=$(openssl rand -hex 24)
  sed "s/CHANGE-ME-run-openssl-rand-hex-24/$path_secret/" server.env.example > server.env
fi
if [ ! -f data/.config.yaml ]; then
  path_secret=$(sed -n 's/^BOT_PATH_SECRET=//p' server.env)
  sed -e "s/CHANGE-ME-run-openssl-rand-hex-24/$path_secret/" \
    -e "s/CHANGE-ME-run-openssl-rand-hex-32/$(openssl rand -hex 32)/" \
    config.example.yaml > data/.config.yaml
fi
chmod 600 server.env data/.config.yaml

if grep -q 'CHANGE-ME' server.env data/.config.yaml; then
  echo "A placeholder secret is still in server.env or data/.config.yaml; replace it." >&2
  exit 1
fi
echo "Secrets generated. Now set your domain, email, time zone and API keys in server.env and data/.config.yaml."
