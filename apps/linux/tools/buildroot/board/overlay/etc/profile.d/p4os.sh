# P4OS - Linux: the console's size and a prompt with colour.
#
# A serial line does not tell Linux how big the terminal is, nor when it
# changes (the board turned): resize asks the terminal on the board's
# screen where its cursor can go (the question goes out on stderr, the
# answer it prints is not needed), before every prompt on the console.
P4_ASK=
[ -n "$P4_CONSOLE" ] && P4_ASK='$(resize >/dev/null)'     # the console (autologin's), not ssh
export PS1="$P4_ASK"'\[\e[1;32m\]\u@\h\[\e[0m\]:\[\e[1;34m\]\w\[\e[0m\]\$ '
unset P4_ASK
alias ls='ls --color=auto'
alias ll='ls -l'
