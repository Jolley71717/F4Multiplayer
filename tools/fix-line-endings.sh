#!/bin/bash
# fix-line-endings.sh [--dry-run] [<worktree>]: gives an existing checkout the line endings its .gitattributes asks for.
# Run it once, after merging the change to "eol=lf": git does not rewrite files it has already checked out, so they keep
# their CRLF (and git warns about each one as it is touched) until this has run.
#
# It turns CRLF into LF in tracked text files whose attributes say eol=lf, and changes nothing else: uncommitted edits,
# staged changes and untracked files stay, and nothing is checked out, stashed or reset. File times are kept, so the
# next build does not start over. It compares git's view (status, index, diff without line endings) before and after,
# and fails if anything differs. Nobody else should be writing to the checkout while it runs.
#
# Exit code: 0 done or nothing to do, 1 something was left or differs (it says what), 2 it did not start.
# Needs bash, git and perl (Git for Windows has all three). Nothing in it belongs to one repository.

set -u
export LC_ALL=C

die() { echo "fix-line-endings: $*" >&2; exit 2; }

dry=
if [ "${1:-}" = --dry-run ]; then dry=1; shift; fi
case ${1:-} in -*) die "usage: $(basename "$0") [--dry-run] [<worktree>]" ;; esac
[ $# -le 1 ] || die "one worktree at a time"
cd "${1:-.}" || die "no folder ${1:-.}"
top=$(git rev-parse --show-toplevel) || die "not a git checkout"
cd "$top" || die "can't enter $top"
command -v perl > /dev/null || die "perl is not on the PATH"
[ -z "$(git ls-files -u | head -n 1)" ] || die "there are unmerged files: finish the merge first"
# what .gitattributes says of any file at all: its "*" line
[ "$(git check-attr eol -- any-file)" = "any-file: eol: lf" ] || die ".gitattributes here does not ask for LF everywhere (* text=auto eol=lf): merge that change first"

tmp=$(mktemp -d) || die "mktemp failed"
trap 'rm -rf "$tmp"' EXIT

# What must be the same before and after. git's warnings about the endings themselves are not part of it.
view() {
	git status --porcelain=v1 -z > "$tmp/$1.status" 2> /dev/null &&
		git ls-files -s -z > "$tmp/$1.index" &&
		git diff --binary --no-color --no-ext-diff --no-textconv --ignore-space-at-eol > "$tmp/$1.diff" 2> /dev/null
}

# "i/<in the index> w/<in the folder> attr/<attributes><TAB><path>", ended by a zero byte.
git ls-files --eol -z > "$tmp/eol" || die "git ls-files failed"
: > "$tmp/todo"
: > "$tmp/stored"
while IFS= read -r -d '' row; do
	info=${row%%$'\t'*} path=${row#*$'\t'}
	case $info in *eol=lf*) ;; *) continue ;; esac
	case $info in *w/crlf*|*w/mixed*) ;; *) continue ;; esac
	[ -f "$path" ] && [ ! -L "$path" ] || continue
	case $info in
		# git would show these as changed once converted: that is a commit's work, not this script's
		i/crlf*|i/mixed*|i/-text*) printf '%s\n' "$path" >> "$tmp/stored" ;;
		*) printf '%s\0' "$path" >> "$tmp/todo" ;;
	esac
done < "$tmp/eol"

count=$(tr -cd '\0' < "$tmp/todo" | wc -c | tr -d ' ')
rc=0
if [ -n "$dry" ]; then
	tr '\0' '\n' < "$tmp/todo"
	echo "fix-line-endings: $count file(s) would change"
elif [ "$count" -gt 0 ]; then
	trap "" INT TERM HUP  # not half way: git would show the converted files as modified
	view before && git diff --name-only --no-ext-diff -z > "$tmp/edited" 2> /dev/null || die "git could not read the checkout"
	perl -e '
		use strict; use warnings;
		my $bad = 0;
		local $/ = "\0";
		open(my $edits, "<:raw", $ARGV[1]) or die "edits: $!\n";
		my %edited = map { chomp; $_ => 1 } <$edits>;
		open(my $same, ">:raw", $ARGV[2]) or die "same: $!\n";
		open(my $list, "<:raw", $ARGV[0]) or die "list: $!\n";
		while (defined(my $path = <$list>)) {
			chomp $path;
			my @st = stat $path;
			# "+<": a file that can not be written fails here, before anything is lost
			my $f;
			if (!@st or !open($f, "+<:raw", $path)) { warn "$path: $!\n"; $bad++; next }
			my $old = do { local $/; <$f> };
			(my $new = $old) =~ s/\r\n/\n/g;
			# the new text is shorter: written over the old one, then cut
			my $ok = seek($f, 0, 0) && print($f $new) && truncate($f, length $new);
			my $why = $!;
			$ok = close($f) && $ok;
			if (!$ok) {
				warn "$path: $why\n"; $bad++;
				if (open($f, ">:raw", $path)) { print $f $old; close $f }
				next;
			}
			utime $st[8], $st[9], $path;
			print $same "$path\0" unless $edited{$path};
		}
		exit($bad ? 1 : 0);
	' "$tmp/todo" "$tmp/edited" "$tmp/same" || { echo "fix-line-endings: the files named above were not converted" >&2; rc=1; }
	# git takes a file whose size changed for a modified one until it is added again. These hold what the index holds, so
	# adding them only records the new size; a file with unstaged edits is never added.
	git update-index -z --stdin < "$tmp/same" || rc=1
	view after || die "git could not read the checkout afterwards"
	for part in status index diff; do
		cmp -s "$tmp/before.$part" "$tmp/after.$part" ||
			{ echo "fix-line-endings: git's $part differs from before: look at it (did something else write here?)" >&2; rc=1; }
	done
	echo "fix-line-endings: $count file(s) to convert, $([ $rc = 0 ] && echo "all done; git's status, index and diff are as before" || echo "see above")"
else
	echo "fix-line-endings: nothing to do"
fi
if [ -s "$tmp/stored" ]; then
	echo "fix-line-endings: left alone, stored with CR in the repository itself (git add --renormalize, then commit):" >&2
	sed 's/^/  /' "$tmp/stored" >&2
	rc=1
fi
exit $rc
