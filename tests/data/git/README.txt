Real outputs of git 2.43 (LC_ALL=C), captured from throwaway repositories (a bare "remote" and
clones, author "Tomáš Čech"), never from a real repository.
status-*.bin: git -c core.quotePath=false -c protocol.ext.allow=never --literal-pathspecs
  --no-optional-locks status --porcelain=v2 -z --branch --untracked-files=all
  --ignore-submodules=all    (NUL separated: read as bytes)
log.txt: git log -n 5 --no-renames --name-only --format=%x1e%h%x1f%an%x1f%at%x1f%s
*.stderr.txt: stderr of the failing push / pull --ff-only named by the file.
  push-noremote: remote is a path that does not exist; push-unreachable: https to a closed port.
*.stderr.txt: also the failing fetch / merge --ff-only @{u} named by the file.
  merge-diverged / merge-localchanges: merge --ff-only after a fetch; fetch-nohost: https to an
  unresolvable host; fetch-nopath: remote is a path that does not exist.
status-submodule.bin: --ignore-submodules=dirty, a submodule checked out one commit after its
  pin ("1 .M SC.."); status-submodule-dirty.bin: the same submodule at its pin with only edits
  and a new file inside it (nothing listed).
