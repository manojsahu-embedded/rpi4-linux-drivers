savedcmd_msdead.mod := printf '%s\n'   msdead.o | awk '!x[$$0]++ { print("./"$$0) }' > msdead.mod
