# Contributing

Start with the [architecture](docs/development/architecture.md) and the guide for the component you are changing in
the [documentation index](docs/README.md). Keep changes focused. Preserve board pin/memory constraints and
no-format storage behavior; update all affected hosts when a protocol changes.

Run [firmware unit tests and build checks](docs/development/firmware-development.md) and
[host checks](docs/development/host-development.md) for affected code.
Pull requests use the same reusable [GitHub validation workflows](docs/releases/README.md#github-workflows).
Keep CI and release builds on the same pinned dependencies; do not bypass release validation.
State whether results came from simulated devices or physical hardware. Hardware access is not required for
software contributions; it is required for hardware qualification claims.

Do not commit credentials, local environments, generated builds, or personal device data.
See [security reporting](SECURITY.md) for sensitive reports.

## Documentation changes

Put each contract or procedure in one place and link to it. Keep guides task-oriented, references precise, and
dated validation results unchanged except for link maintenance. Internal refactors need documentation changes
only when an interface or operating procedure changes. Write for the reader's task: explain why a constraint
matters, state each limitation in its authoritative home, and avoid repeated closing disclaimers.

Choose the content's home from the [documentation ownership section](docs/README.md#documentation-ownership).
Host READMEs own client-specific setup and operation. Link to them rather than duplicating their instructions.
List each topic once in the map's authoritative document column. Dated records share one directory entry.
When moving a page, update incoming links, including absolute GitHub links used on PyPI.

Run `python3 tests/docs/check_docs.py` and `git diff --check` after moving or editing documents. For changes to the
checker, also run `python3 -m unittest discover -s tests/docs -v`.

## Repository maintenance

`./tools/host/remove-local-branches.sh --help` shows usage. Running the script force-deletes every local branch
except `main`, including unmerged branches. It does not touch remote branches and stops if another worktree has a
non-main branch checked out. Retain needed commits and move affected worktrees before running it.
