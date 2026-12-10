#!/bin/sh
# Keeps the owner's notes repository in step with GitHub for Anduril's notes tools:
# commits what Anduril wrote, takes the owner's changes, and pushes, every NOTES_SYNC_INTERVAL seconds.
set -eu

repo_dir=${NOTES_DIR:-/notes}
branch=${NOTES_BRANCH:-main}
interval=${NOTES_SYNC_INTERVAL:-120}
key=${NOTES_KEY:-/run/secrets/notes-key}
known_hosts=${NOTES_KNOWN_HOSTS:-/etc/notes-sync/known_hosts}
lock_wait=${NOTES_LOCK_WAIT:-30}

log() {
    printf '%s notes-sync: %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" >&2
}

if [ -z "${NOTES_REPO:-}" ]; then
    log "NOTES_REPO is empty: set it in .env, as the README's Memory section says"
    exit 1
fi
if [ -d "$key" ]; then
    log "$key is a folder, made by Docker because notes-key was missing: remove it with rmdir, then create the key"
    exit 1
fi
if [ ! -f "$key" ]; then
    log "no deploy key at $key: create notes-key, as the README's Memory section says"
    exit 1
fi

key_copy=$(mktemp)
trap 'rm -f "$key_copy"' EXIT
cat "$key" >"$key_copy"
chmod 600 "$key_copy"
export GIT_SSH_COMMAND="ssh -i $key_copy -o IdentitiesOnly=yes -o StrictHostKeyChecking=yes -o UserKnownHostsFile=$known_hosts"

git config --global user.name "Anduril"
git config --global user.email "anduril@notes.invalid"
git config --global init.defaultBranch "$branch"
git config --global core.quotePath false
git config --global --replace-all safe.directory "$repo_dir"

if [ ! -d "$repo_dir/.git" ]; then
    if [ -n "$(ls -A "$repo_dir" 2>/dev/null)" ]; then
        log "$repo_dir has files but is not a repository: move them away, then restart"
        exit 1
    fi
    git clone --quiet "$NOTES_REPO" "$repo_dir"
    log "cloned the notes repository"
fi
cd "$repo_dir"

commit_local() {
    git add -A || return 1
    if ! git diff --cached --quiet; then
        git commit --quiet -m "$1" || return 1
    fi
}

# A note keeps Anduril's version in place when the owner did not touch it:
# new on her side only, or unchanged on GitHub since the last common commit.
untouched_by_owner() {
    if git cat-file -e "origin/$branch:$1" 2>/dev/null; then
        [ -n "$base" ] && git diff --quiet "$base" "origin/$branch" -- "$1"
    else
        [ -z "$base" ] || ! git cat-file -e "$base:$1" 2>/dev/null
    fi
}

save_and_reset() {
    saved=$1
    stamp=$(date '+%Y-%m-%d %H%M')
    commit_local "notes: Anduril's notes" || return 1
    base=""
    if base=$(git merge-base HEAD "origin/$branch"); then
        git diff --name-only --diff-filter=AM "$base" HEAD >"$saved/list" || return 1
    else
        git ls-tree -r --name-only HEAD >"$saved/list" || return 1
    fi
    n=0
    while IFS= read -r file; do
        n=$((n + 1))
        if git diff --quiet "origin/$branch" HEAD -- "$file"; then
            continue
        fi
        git show "HEAD:$file" >"$saved/$n" || return 1
        printf '%s\n' "$file" >"$saved/$n.name"
        if untouched_by_owner "$file"; then
            : >"$saved/$n.own"
        fi
    done <"$saved/list"
    git reset --quiet --hard "origin/$branch" || return 1
    reset_done=1
    for name_file in "$saved"/*.name; do
        [ -e "$name_file" ] || continue
        file=$(cat "$name_file")
        if [ -e "${name_file%.name}.own" ]; then
            target=$file
        else
            target="${file%.md} (conflicto Anduril $stamp).md"
            log "kept Anduril's version of a note that the owner also changed, as a conflict copy"
        fi
        mkdir -p "$(dirname "$target")" || return 1
        cp "${name_file%.name}" "$target" || return 1
    done
    commit_local "notes: keep Anduril's lines that clashed with the owner's"
}

keep_conflict_copies() {
    reset_done=""
    saved=$(mktemp -d) || return 1
    if save_and_reset "$saved"; then
        rm -rf "$saved"
        return 0
    fi
    if [ -n "$reset_done" ]; then
        log "could not restore Anduril's notes after a clash; her versions are kept in $saved"
    else
        rm -rf "$saved"
    fi
    return 1
}

merge_remote() {
    commit_local "notes: Anduril's notes" || return 1
    if git rev-parse --verify --quiet "refs/remotes/origin/$branch" >/dev/null; then
        if ! git rev-parse --verify --quiet HEAD >/dev/null; then
            git checkout --quiet -B "$branch" "origin/$branch" || return 1
        elif ! git rebase --quiet --autostash "origin/$branch" >/dev/null 2>&1; then
            git rebase --abort >/dev/null 2>&1 || true
            keep_conflict_copies || return 1
        fi
    fi
}

sync_once() {
    git fetch --quiet origin || return 1
    # The voice server takes the same lock while it writes a note, so no line lands mid-merge.
    exec 9>"$repo_dir/.git/anduril-notes.lock"
    if ! flock -w "$lock_wait" 9; then
        exec 9>&-
        log "the notes are busy: Anduril is writing; trying again later"
        return 1
    fi
    merge_status=0
    merge_remote || merge_status=1
    exec 9>&-
    [ "$merge_status" -eq 0 ] || return 1
    if git rev-parse --verify --quiet HEAD >/dev/null &&
        [ "$(git rev-parse HEAD)" != "$(git rev-parse --verify --quiet "origin/$branch" || true)" ]; then
        git push --quiet origin "HEAD:refs/heads/$branch" || return 1
    fi
}

if [ -n "${NOTES_SYNC_ONCE:-}" ]; then
    sync_once
    exit $?
fi

while :; do
    if ! sync_once; then
        log "sync failed; trying again in ${interval}s"
    fi
    sleep "$interval"
done
