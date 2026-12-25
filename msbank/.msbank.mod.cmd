savedcmd_msbank.mod := printf '%s\n'   msbank.o | awk '!x[$$0]++ { print("./"$$0) }' > msbank.mod
