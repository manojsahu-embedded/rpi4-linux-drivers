savedcmd_msrace.mod := printf '%s\n'   msrace.o | awk '!x[$$0]++ { print("./"$$0) }' > msrace.mod
