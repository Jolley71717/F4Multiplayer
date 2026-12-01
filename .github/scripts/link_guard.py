"""Finds the links in an issue, comment or discussion text that the usual malware spam uses (link-guard.yml).

Throwaway accounts comment with a "fix" or a "log tool" to download from outside GitHub: an archive or program on a
Discord CDN, a file locker or a shortener. A text is flagged when it has
  - a link to an archive or a program (.zip, .7z, .exe, .msi, .scr, .ps1, ...: ARCHIVE_OR_PROGRAM, also with a query
    string such as ?ex=), or a GitHub zipball, tarball or codeload download, outside the allowed hosts and paths
    (ALLOWED_*), or
  - a link of any kind to a Discord upload or invite host, a file locker or a link shortener (OUTSIDE_HOSTS), with or
    without http:// (without it, only with a path after the host).
Files players attach through GitHub's own uploader (github.com/user-attachments/..., the githubusercontent hosts), this
repository's releases and main branch, and F4SE's downloads are not flagged.

    python3 -I link_guard.py [--repo owner/name] [FILE]     the text from FILE, or from stdin

Prints one line per flagged host, "<host> <why>", the host cut to [a-z0-9.-] so a line can't be a workflow command or
markdown, and never the URL. Exit 0: nothing flagged, 1: flagged, 2: bad arguments."""

import argparse
import posixpath
import re
import sys
import urllib.parse

ARCHIVE_OR_PROGRAM = {
    # archives and disk images (Windows opens and mounts them)
    "zip", "7z", "rar", "tar", "gz", "tgz", "bz2", "xz", "zst", "cab", "iso", "img", "vhd", "vhdx",
    # programs, installers, and the scripts and libraries Windows runs or loads (.js, .py and .sh are left out: a link
    # to one is far more often a page about code than a download)
    "exe", "msi", "msix", "msixbundle", "appx", "appxbundle", "scr", "pif", "bat", "cmd", "ps1", "psm1", "vbs",
    "vbe", "jse", "wsf", "wsh", "hta", "lnk", "reg", "cpl", "dll", "jar",
}

# Hosts flagged with any link to them: Discord uploads and invites, file lockers, link shorteners. A host matches
# itself and its subdomains.
OUTSIDE_HOSTS = {
    # Discord
    "cdn.discordapp.com", "media.discordapp.net", "discord.gg", "discord.new", "discordapp.com",
    "discord.com/invite",
    # file lockers and transfer sites
    "mediafire.com", "mega.nz", "mega.co.nz", "mega.io", "anonfiles.com", "anonfile.com", "anonfiles.me",
    "anonymfile.com", "bayfiles.com", "letsupload.cc", "gofile.io", "pixeldrain.com", "pixeldra.in", "dropbox.com",
    "dropboxusercontent.com", "db.tt", "drive.google.com", "drive.usercontent.google.com", "docs.google.com/uc",
    "transfer.sh", "wetransfer.com", "we.tl", "sendspace.com", "zippyshare.com", "1fichier.com", "file.io",
    "catbox.moe", "filebin.net", "tmpfiles.org", "uploadhaven.com", "krakenfiles.com", "workupload.com", "qu.ax",
    "uploadnow.io", "sendgb.com", "onedrive.live.com", "1drv.ms", "files.fm", "terabox.com", "teraboxapp.com",
    "rapidgator.net", "uptobox.com", "solidfiles.com", "filedropper.com", "bowfile.com", "hidrive.com",
    "dosya.co", "upload.ee", "userscloud.com", "send.cm", "ufile.io", "fileditch.com",
    # link shorteners (they hide where a download is)
    "bit.ly", "tinyurl.com", "is.gd", "cutt.ly", "shorturl.at", "rb.gy", "t.ly", "goo.su", "rebrand.ly", "ow.ly",
    "tiny.cc", "s.id", "v.gd",
}

# GitHub's own attachment hosts: files players attach with GitHub's uploader.
ALLOWED_HOSTS = {"user-images.githubusercontent.com", "private-user-images.githubusercontent.com",
                 "objects.githubusercontent.com", "github-production-user-asset-6210df.s3.amazonaws.com"}
# F4SE, which players install and link: its own site, and its releases on GitHub.
ALLOWED_DOWNLOAD_HOSTS = {"f4se.silverlock.org"}
# Paths allowed per GitHub host: the uploader's (new and old) on github.com, F4SE's releases, and this repository's
# releases and main branch (added from --repo). Not any ref of this repository: GitHub serves a commit pushed to any
# fork under the parent's path too. Another repository's archives, and GitHub's zipball, tarball and codeload
# downloads, are flagged: the summary says which host, and unhiding a comment is one click.
ALLOWED_GITHUB_PATHS = {
    "github.com": [re.compile(r"^/user-attachments/(files|assets)/"), re.compile(r"^/[^/]+/[^/]+/files/\d+/"),
                   re.compile(r"^/ianpatt/f4se/releases/download/")],
    "raw.githubusercontent.com": [],
}
# GitHub downloads whose path has no file extension
GITHUB_ARCHIVE_PATH = re.compile(r"^/[^/]+/[^/]+/(zipball|tarball)(/|$)")

# A link: with a scheme, or starting with www. (GitHub links both). The scheme's and a host's lengths are bounded so a
# long run of letters and dots can't make the search quadratic (a comment holds up to 65,536 characters).
# A backslash is part of the link: browsers read it as a slash.
LINK = re.compile(r"""(?i)\b(?:[a-z][a-z0-9+.-]{0,30}://|www\.)[^\s<>"'`\]\[(){}|]+""")
# A bare host and path (no scheme): "cdn.discordapp.com/attachments/...". It must have a path, so prose and code
# ("this->s.id") don't match, and it is checked only against OUTSIDE_HOSTS: a bare "F4Multiplayer-0.26.1.zip" is a
# file name, not a host on the .zip domain.
BARE = re.compile(r"""(?i)(?<![\w.@/>-])((?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.){1,10}[a-z]{2,63})"""
                  r"""(/[^\s<>"'`\\\]\[(){}|]*)""")


def clean_host(host):
    return re.sub(r"[^a-z0-9.-]", "", host.lower())[:100].strip(".") or "unknown-host"


def outside_host(host, path):
    """The OUTSIDE_HOSTS entry that host (and path) fall under, or None."""
    path = posixpath.normpath("/" + path.lower())  # as a browser resolves "." and ".."
    for entry in OUTSIDE_HOSTS:
        name, _, prefix = entry.partition("/")
        if (host == name or host.endswith("." + name)) and (not prefix or path.lstrip("/").startswith(prefix)):
            return entry
    return None


def names_a_file(text):
    """True when text (a path, or a query value) ends with an archive or program extension."""
    text = urllib.parse.unquote(urllib.parse.unquote(text)).strip().rstrip("/").lower()
    last = re.split(r"[/\\=&;]", text)[-1]
    if "." not in last:
        return False
    return last.rsplit(".", 1)[1].strip() in ARCHIVE_OR_PROGRAM


def check(text, repo=""):
    """[(host, why)] for each flagged link in text, one per host and reason."""
    allowed_paths = {host: list(paths) for host, paths in ALLOWED_GITHUB_PATHS.items()}
    if re.fullmatch(r"[\w.-]+/[\w.-]+", repo or ""):
        own = "^/" + re.escape(repo.lower())
        allowed_paths["github.com"].append(re.compile(own + r"/(releases/download|(blob|tree|raw)/main)/"))
        allowed_paths["raw.githubusercontent.com"].append(re.compile(own + r"/(refs/heads/)?main/"))
    found = []

    def add(host, why):
        item = (clean_host(host), why)
        if item not in found:
            found.append(item)

    for match in LINK.finditer(text):
        url = match.group(0).rstrip(".,;:!?*_~'\"").replace("\\", "/")
        if url.lower().startswith("www."):
            url = "http://" + url
        try:
            parts = urllib.parse.urlsplit(url)
            host = (parts.hostname or "").rstrip(".")
        except ValueError:
            continue
        if not host:
            continue
        path = urllib.parse.unquote(urllib.parse.unquote(parts.path or "/")).replace("\\", "/")
        # A browser resolves "." and ".." (also written %2e) before it asks: such a path gets no allowance.
        dotted = any(segment in (".", "..") for segment in path.split("/"))
        entry = outside_host(host, path)
        if entry:
            add(host, "download, invite or shortener host")
            continue
        if host in ALLOWED_HOSTS or host in ALLOWED_DOWNLOAD_HOSTS:
            continue
        github = "github.com" if host == "www.github.com" else host
        if not dotted and any(p.search(path.lower()) for p in allowed_paths.get(github, [])):
            continue
        query = [value for _, value in urllib.parse.parse_qsl(parts.query, keep_blank_values=True)]
        if (names_a_file(path) or any(names_a_file(v) for v in query) or host.endswith((".zip", ".mov"))
                or host == "codeload.github.com"
                or (github == "github.com" and GITHUB_ARCHIVE_PATH.search(path.lower()))):
            add(host, "link to an archive or program outside GitHub's attachments")
    for match in BARE.finditer(text):
        host, path = match.group(1).lower(), match.group(2)
        if outside_host(host, path):
            add(host, "download, invite or shortener host")
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--repo", default="", help="owner/name, whose own files and releases are not flagged")
    parser.add_argument("file", nargs="?", help="the text to check (default: stdin)")
    args = parser.parse_args(argv)
    if args.file:
        with open(args.file, encoding="utf-8", errors="replace") as f:
            text = f.read()
    else:
        text = sys.stdin.read()
    found = check(text, args.repo)
    for host, why in found:
        print(f"{host} {why}")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
