#!/bin/sh

protocols='(https?|gopher|gemini|ftps?|git)'
host='([a-zA-Z0-9.-]+|\[[0-9a-fA-F:.]+\])(:[0-9]+)?'
urlpath="[][a-zA-Z0-9./:@\$&%?+,#=_~!;*'()-]*"
urlregex="(($protocols://|www\.)$host$urlpath)|(magnet:\?xt=urn:btih:[a-zA-Z0-9]+$urlpath)"

# The terminal already joins soft-wrapped rows. Never join hard newlines.
urls=$(grep -aEio "$urlregex" | awk '
    {
        url = $0
        sub(/[.,;!?]+$/, "", url)
        while (url ~ /\)$/) {
            copy = url
            left = gsub(/\(/, "", copy)
            right = gsub(/\)/, "", copy)
            if (right <= left) break
            sub(/\)$/, "", url)
        }
        while (url ~ /]$/) {
            copy = url
            left = gsub(/\[/, "", copy)
            right = gsub(/]/, "", copy)
            if (right <= left) break
            sub(/]$/, "", url)
        }
        if (tolower(url) ~ /^www\./) url = "http://" url
        print url
    }
' | sort -u)

[ -n "$urls" ] || exit 1

case ${2:-o} in
    c) prompt='Copy which URL?' ;;
    o) prompt='Follow which URL?' ;;
    *) exit 1 ;;
esac

chosen=$(printf '%s\n' "$urls" | dmenu -w "$1" -i -p "$prompt" -l 10) || exit 0
[ -n "$chosen" ] || exit 0
printf '%s\n' "$urls" | grep -Fxq -- "$chosen" || exit 1
printf '%s' "$chosen" | xclip -selection clipboard || exit 1

if [ "${2:-o}" = o ]; then
    setsid xdg-open "$chosen" </dev/null >/dev/null 2>&1 &
fi
