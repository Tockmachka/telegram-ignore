#!/bin/sh
set -eu
umask 077
cd "$(dirname "$0")"
bin="$HOME/.local/bin/telegram-ignore"
app="$HOME/.local/opt/telegram-ignore"
entry="$HOME/.local/share/applications/telegram-ignore.desktop"
config="$HOME/.config/telegram-ignore/config.json"

[ "$(id -u)" != 0 ] || { echo 'Запусти без sudo.' >&2; exit 1; }
case "$HOME" in *[!a-zA-Z0-9_./-]*) echo 'Нужен HOME без пробелов и специальных символов.' >&2; exit 1;; esac
if [ -e "$bin" ] || [ -L "$bin" ]; then
    [ "$(readlink "$bin" || :)" = "$app/telegram-ignore" ] || {
        echo "Уже существует другой лаунчер: $bin. Не перезаписываю." >&2
        exit 1
    }
fi
if [ -e "$entry" ] && ! awk -v expected="TryExec=$bin" '$0==expected {ok=1} END {exit !ok}' "$entry"; then
    echo "Ярлык уже занят: $entry" >&2
    exit 1
fi
[ -x "$HOME/.local/opt/Telegram/Telegram" ] || {
    echo 'Установи официальный клиент в ~/.local/opt/Telegram/Telegram (см. README.md).' >&2
    exit 1
}
./telegram-ignore --check
mkdir -p "$app" "$(dirname "$bin")" "$(dirname "$entry")" "$(dirname "$config")"
install -m 600 ignore.c layout.py verify.c README.md "$app/"
install -m 700 telegram-ignore "$app/telegram-ignore"
if [ ! -L "$bin" ]; then ln -s "$app/telegram-ignore" "$bin"; fi
if [ ! -e "$config" ]; then
    printf '%s\n' '{"enabled": true, "ignore": []}' > "$config"
fi
sed "s|@LAUNCHER@|$bin|g" telegram-ignore.desktop.in > "$entry"
echo "Готово. Укажи username в $config, выйди из Telegram через трей и запусти Telegram Ignore."
