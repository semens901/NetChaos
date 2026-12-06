#!/usr/bin/env bash
set -u

export LC_ALL=C

usage() {
    cat <<'EOF'
Использование: net_reset.sh ИНТЕРФЕЙС HANDLE

Аварийный сброс для тестовой Arch VM. Укажите интерфейс и handle,
заданные при установке тестового корневого netem (например, 1a:).
При потере SSH запустите скрипт из консоли VirtualBox.

Для удаления нужны права root или CAP_NET_ADMIN. Скрипт не вызывает
sudo сам. Он не восстанавливает прежний qdisc и не проверяет связность.
Не запускайте его одновременно с другой настройкой tc на интерфейсе.
EOF
}

fail() {
    printf 'net_reset: %s\n' "$1" >&2
    exit 1
}

if [[ $# -eq 1 && ( $1 == -h || $1 == --help ) ]]; then
    usage
    exit 0
fi
if [[ $# -ne 2 ]]; then
    usage >&2
    exit 2
fi

iface=$1
if [[ ! $iface =~ ^[a-zA-Z0-9_.][a-zA-Z0-9_.-]{0,14}$ || $iface == . || $iface == .. ]]; then
    fail "Недопустимое имя интерфейса: $iface."
fi
if [[ ! $2 =~ ^([[:xdigit:]]{1,4}):$ ]]; then
    fail 'Укажите handle корневой очереди: от 1 до 4 шестнадцатеричных цифр и двоеточие.'
fi
major=$((16#${BASH_REMATCH[1]}))
(( major != 0 )) || fail 'Нулевой handle не допускается.'
printf -v expected_handle '%x:' "$major"
command -v tc >/dev/null || fail 'Утилита tc не найдена.'

read_root() {
    local listing record kind handle scope rest
    root_kind=''
    root_handle=''
    listing=$(tc qdisc show dev "$iface") || fail "Не удалось прочитать qdisc интерфейса $iface."
    while read -r record kind handle scope rest; do
        [[ $record == qdisc && $scope == root ]] || continue
        [[ -z $root_kind ]] || fail "Несколько записей root на $iface; изменений не внесено этой проверкой."
        root_kind=$kind
        root_handle=$handle
    done <<< "$listing"
}

read_root
if [[ $root_kind != netem ]]; then
    printf 'На %s нет корневого netem. Изменений нет.\n' "$iface"
    exit 0
fi
if [[ $root_handle != "$expected_handle" ]]; then
    fail "На $iface найден netem $root_handle, ожидался $expected_handle. Изменений нет."
fi

tc qdisc del dev "$iface" root handle "$expected_handle" ||
    fail "Не удалось удалить netem $expected_handle с $iface. Проверьте права и текущее состояние qdisc."

read_root
[[ $root_kind != netem ]] || fail "После удаления на $iface всё ещё есть корневой netem ($root_handle)."
printf 'Корневой netem %s удалён с %s. Проверьте связность отдельно.\n' "$expected_handle" "$iface"
