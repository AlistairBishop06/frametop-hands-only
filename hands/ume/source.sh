# Shared pinned source for inference and the user-level camera hook.
ume_rev=e5ca07ae9df91d70e44e90c5563a96115c7f9c89
ume_source() {
    local work=$1
    ume_src=$work/umeframe-$ume_rev
    if [[ ! -f $ume_src/.ready ]] || ! git -C "$ume_src" cat-file -e "$ume_rev^{commit}" 2>/dev/null; then
        mkdir -p "$ume_src"
        git -C "$ume_src" init -q
        git -C "$ume_src" fetch -q --depth 1 https://github.com/Minty245/UmeFrame.git "$ume_rev"
        [[ $(git -C "$ume_src" rev-parse FETCH_HEAD) == "$ume_rev" ]]
        git -C "$ume_src" archive "$ume_rev" | tar -x -C "$ume_src"
        touch "$ume_src/.ready"
    fi
}
