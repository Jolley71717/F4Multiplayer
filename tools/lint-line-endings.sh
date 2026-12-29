#!/bin/bash
# lint-line-endings.sh [--selftest]: fails when the line-ending rule is lost. Every text file is LF, in the repository
# and in every working folder; a mix is what makes git warn "LF will be replaced by CRLF" at each edit.
# It reads the index. tools/check-files.sh runs it, in the Linux tests:
#   - .gitattributes has the line "* text=auto eol=lf"
#   - no tracked text file is stored with a carriage return
#   - no tracked text file is exempt from the rule (*.cmd and *.bat have eol=crlf: cmd.exe needs it)
# Exit code: 0 clean, 1 a finding, 2 a git error. bash and git only.

set -u
export LC_ALL=C

die() { echo "lint-line-endings: $*" >&2; exit 2; }

check() {
	local rows row info path text bad=0 n=0
	rows=$(mktemp) || die "mktemp failed"
	git ls-files --eol -z > "$rows" || { rm -f "$rows"; die "git ls-files failed"; }
	git show :.gitattributes 2> /dev/null | grep -qE '^\*[[:space:]]+text=auto[[:space:]]+eol=lf[[:space:]]*$' ||
		{ echo ".gitattributes: the line \"* text=auto eol=lf\" is gone"; bad=1; }
	while IFS= read -r -d '' row; do
		info=${row%%$'\t'*} path=${row#*$'\t'}
		n=$((n + 1))
		text=1
		case $info in
			i/crlf*|i/mixed*) echo "$path: stored with CR line ends"; bad=1 ;;
			# git takes a file with a lone CR for a binary one: a real one holds a zero byte
			i/-text*)
				text=
				if [ "$(git cat-file blob ":$path" | tr -cd '\0' | wc -c)" -eq 0 ] && [ "$(git cat-file blob ":$path" | tr -cd '\r' | wc -c)" -gt 0 ]; then
					echo "$path: stored with a CR inside a line"; bad=1
				fi ;;
			i/lf*) ;;
			*) text= ;;  # empty, or a submodule
		esac
		[ -n "$text" ] || continue
		case $path:$info in
			*.cmd:*eol=crlf*|*.bat:*eol=crlf*|*:*eol=lf*) ;;
			*) echo "$path: .gitattributes gives it another line ending than LF (${info##*attr/})"; bad=1 ;;
		esac
	done < "$rows"
	rm -f "$rows"
	[ "$n" -gt 0 ] || die "git lists no files"
	if [ "$bad" = 0 ]; then echo "lint-line-endings: $n files, all LF"
	else echo "lint-line-endings: convert the files named above to LF and git add them again (.gitattributes has the rule)"; fi
	return "$bad"
}

selftest() {
	local dir failed=0
	dir=$(mktemp -d) || die "mktemp failed"
	trap 'rm -rf "'"$dir"'"' EXIT
	unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE
	cd "$dir" && git init -q . || die "git init"
	put() { git update-index --add --cacheinfo "100644,$(git hash-object -w --stdin --no-filters),$1"; }  # as is, past the rule
	attrs() { printf "$1" > .gitattributes; put .gitattributes < .gitattributes; }
	t() {  # t <name> <exit code> <text the output must hold>
		local out rc
		out=$(check); rc=$?
		if [ "$rc" = "$2" ] && [[ $out == *"$3"* ]]; then echo "ok   $1"
		else echo "FAIL $1: exit $rc, wanted $2 and \"$3\""; echo "$out" | sed 's/^/     /'; failed=1; fi
	}
	local rule='* text=auto eol=lf\n*.cmd text eol=crlf\n'
	attrs "$rule"
	printf 'a\nb\n' | put a.txt
	printf 'a\n' | put 'with space.cpp'
	printf 'echo\n' | put run.cmd
	printf 'P\0\r\n\r' | put icon.bin
	printf '' | put empty.txt
	t "LF files, a .cmd, a binary and an empty file pass" 0 "all LF"
	printf 'a\r\nb\r\n' | put a.txt; t "a CRLF file" 1 "a.txt: stored with CR"
	printf 'a\r\nb\n' | put a.txt; t "a mixed file" 1 "a.txt: stored with CR"
	printf 'a\rb\n' | put a.txt; t "a CR inside a line" 1 "a.txt: stored with a CR"
	printf 'a\n' | put a.txt; t "LF again" 0 "all LF"
	attrs '* text=auto eol=crlf\n'; t "the rule turned back" 1 "is gone"
	attrs '* text=auto\n'; t "the rule without its ending" 1 "is gone"
	attrs "$rule"'*.cpp text eol=crlf\n'; t "another ending for one type" 1 "with space.cpp: .gitattributes"
	attrs "$rule"'*.cpp -text\n'; t "a text type taken out of the rule" 1 "with space.cpp: .gitattributes"
	attrs "$rule"; t "the rule again" 0 "all LF"
	[ "$failed" = 0 ] && echo "lint-line-endings: selftest passed"
	return "$failed"
}

case ${1:-} in
	--selftest) selftest ;;
	'') cd "$(git rev-parse --show-toplevel)" || die "not a git checkout"; check ;;
	*) die "usage: $(basename "$0") [--selftest]" ;;
esac
