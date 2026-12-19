# P4OS - Linux: the console's size and a prompt with colour.
#
# The console (hvc0) takes the terminal's size from the app and its
# changes (the board turned) as SIGWINCH; at login resize asks the
# terminal once more, for the case its size came before the console was
# open. On a serial line (ttyS0) nothing tells Linux the size: resize
# before every prompt there.
case "$(tty)" in
    /dev/hvc0) resize >/dev/null; P4_ASK= ;;
    /dev/ttyS0) P4_ASK='$(resize >/dev/null)' ;;
    *) P4_ASK= ;;
esac
export PS1="$P4_ASK"'\[\e[1;32m\]\u@\h\[\e[0m\]:\[\e[1;34m\]\w\[\e[0m\]\$ '
unset P4_ASK
alias ls='ls --color=auto'
alias ll='ls -l'
