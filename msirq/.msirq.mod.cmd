savedcmd_msirq.mod := printf '%s\n'   msirq.o | awk '!x[$$0]++ { print("./"$$0) }' > msirq.mod
