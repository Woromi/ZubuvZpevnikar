#!/bin/bash
# Copies the icons the app uses from an installed Breeze icon theme (KDE, LGPL-3.0) into
# app/icons/theme/ as two small themes, zpevnikar-light and zpevnikar-dark, that the app bundles
# for systems without an icon theme (Windows, macOS, a bare Linux). Run it after the app starts
# using a new icon name (QIcon::fromTheme), then commit app/icons/theme/.
#   packaging/update-icons.sh [/usr/share/icons]
set -euo pipefail
source_dir="${1:-/usr/share/icons}"
here="$(cd "$(dirname "$0")/.." && pwd)"
target="$here/app/icons/theme"
names=(application-pdf audio-volume-high audio-volume-muted configure document-edit
       document-import document-new document-open document-save download edit-copy edit-cut
       edit-delete edit-find edit-paste edit-redo edit-undo folder-git folder-open
       format-justify-fill go-down go-home go-up checkmark list-add media-playback-pause
       media-playback-start media-playlist-repeat media-seek-backward media-seek-forward
       media-skip-backward object-locked tab-close tag tools-check-spelling tools-wizard
       vcs-commit vcs-diff vcs-pull vcs-push view-list-details view-media-playlist view-refresh
       window-close zoom-out)
sizes=(16 22 24)
for variant in light dark; do
    from="$source_dir/breeze"
    [ "$variant" = dark ] && from="$source_dir/breeze-dark"
    theme="$target/zpevnikar-$variant"
    rm -rf "$theme"
    mkdir -p "$theme"
    dirs=()
    for name in "${names[@]}"; do
        found=0
        for size in "${sizes[@]}"; do
            for context in actions places status mimetypes emblems; do
                file="$from/$context/$size/$name.svg"
                [ -e "$file" ] || continue
                mkdir -p "$theme/$context/$size"
                cp -L "$file" "$theme/$context/$size/$name.svg" # links resolved: plain files
                dirs+=("$context/$size")
                found=1
                break
            done
        done
        [ "$found" = 1 ] || { echo "missing in $from: $name" >&2; exit 1; }
    done
    mapfile -t unique < <(printf '%s\n' "${dirs[@]}" | sort -u)
    {
        echo "[Icon Theme]"
        echo "Name=Zpěvníkář $variant (Breeze)"
        echo "Comment=The icons Zpěvníkář uses, from KDE's Breeze (LGPL-3.0)"
        echo "Directories=$(IFS=,; echo "${unique[*]}")"
        for dir in "${unique[@]}"; do
            echo
            echo "[$dir]"
            echo "Size=${dir#*/}"
            echo "Type=Fixed"
        done
    } > "$theme/index.theme"
done
cp "$source_dir/../common-licenses/LGPL-3" "$target/LGPL-3.0.txt" 2>/dev/null ||
    cp /usr/share/common-licenses/LGPL-3 "$target/LGPL-3.0.txt"
cat > "$target/README.md" <<'TEXT'
# Bundled icons

The icons of `zpevnikar-light/` and `zpevnikar-dark/` are KDE's Breeze icons
(https://invent.kde.org/frameworks/breeze-icons), © the Breeze authors (Uri Herrera and others),
licensed under the GNU Lesser General Public License version 3 (`LGPL-3.0.txt`). They are copied
unchanged by `packaging/update-icons.sh`; the app uses them where the system has no icon theme.
TEXT
echo "icons: $(find "$target" -name '*.svg' | wc -l) files"
