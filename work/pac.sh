set -euo pipefail
export PATH=/usr/bin:$PATH
root="$(pwd)/work/sdk"
pacman --config "$(pwd)/work/pacman.conf" --root "$root" --dbpath "$root/var/lib/pacman" --cachedir "$root/var/cache/pacman/pkg" --logfile "$root/var/log-pacman.log" --gpgdir /etc/pacman.d/gnupg --noconfirm --needed --noprogressbar "$@"