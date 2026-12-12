# P4OS - Linux: the console's size, asked to the terminal on the board's
# screen (it answers where the cursor ends up), and a prompt with colour.
[ "$(tty)" = /dev/ttyS0 ] && resize >/dev/null 2>&1
export PS1='\[\e[1;32m\]\u@\h\[\e[0m\]:\[\e[1;34m\]\w\[\e[0m\]\$ '
alias ls='ls --color=auto'
alias ll='ls -l'
