#!/bin/sh
# Interrupt a real game rather than constructing synthetic checkpoint data.
set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
unzip -q "${1:-build-atw/nethack-atw.zip}" -d "$work"
t4=${T800:-/opt/llvm-t800}/bin/t4
cd "$work/NETHACK"
printf '\nOPTIONS=name:wizard-Val-Hum-Fem-Law,!tutorial,playmode:debug\n' >>nethack.cnf

play() {
    timeout 60 "$t4" "$1" -sm 22 -sr -se -ss -sb nethack.btl >"$2" 2>&1
}
require_line() {
    grep -aFq "$2" "$1" || { echo "Missing $2 in $1" >&2; exit 1; }
}
visit() {
    # Wizard level teleport (Ctrl-V).
    for level in "$@"; do printf '\026%s\n' "$level"; done
}
# Ending the input stream leaves the same files as a disconnected link.
{ printf ' '; visit 2 3 4 5 6 7 8 9 10; } | play -s4 interrupted.log || :
require_line interrupted.log 'nhwin: input exhausted'
require_line interrupted.log 'Dlvl:10 '
for level in 0 1 2 3 4 5 6 7 8 9 10; do test -s "wizard_9.$level"; done
sha256sum wizard_9.* >original.sha
printf n | play -s4 decline.log
require_line decline.log 'Recover it?'
sha256sum -c --status original.sha

# A missing or mismatched level must not consume the other files.
mv wizard_9.10 ../level10
printf y | play -s8 missing.log || :
require_line missing.log 'Recovery failed'
test ! -e save/wizard.svh
cp wizard_9.9 wizard_9.10
printf y | play -s8 mismatch.log || :
require_line mismatch.log 'Recovery failed'
test ! -e save/wizard.svh
mv ../level10 wizard_9.10
sha256sum -c --status original.sha

# Recover on the other CPU, decline keeping the wizard save, revisit the
# other nine levels and save normally. Restore the result on the first CPU.
{ printf yn; visit 9 8 7 6 5 4 3 2 1; printf 'Sy  '; } | play -s8 recovered.log
require_line recovered.log 'welcome back to NetHack!'
for level in 10 9 8 7 6 5 4 3 2 1; do
    require_line recovered.log "Dlvl:$level "
done
require_line recovered.log 'RESULT 0'
test -s save/wizard.svh
printf 'nSy  ' | play -s4 restored.log
require_line restored.log 'welcome back to NetHack!'
require_line restored.log 'RESULT 0'
test -s save/wizard.svh

# Concurrent save + checkpoint or a truncated save must stop safely.
cp save/wizard.svh ../good.svh
cp ../good.svh wizard_9.0
printf y | play -s4 conflict.log || :
require_line conflict.log 'Both a save and a checkpoint exist'
cmp ../good.svh wizard_9.0
cmp ../good.svh save/wizard.svh
rm wizard_9.0
printf bad >save/wizard.svh
printf y | play -s4 short.log || :
require_line short.log 'Invalid save'
test "$(cat save/wizard.svh)" = bad
test ! -e wizard_9.0
echo 'Checkpoint preservation, recovery through ten levels and cross-CPU restore passed'
