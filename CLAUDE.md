# Working on this fork

This repository is a fork: `SerjTargarien/stadiacast-esp32` (`origin`) of
`erikb-lab/stadiacast-esp32` (upstream, maintained by Erik). The fork's `main`
carries fork-only changes that must never reach upstream. Respect the
maintainer's time: an upstream pull request must contain only the change it
is about.

## Rule: building an upstream pull request

Applies only when preparing a branch meant for a pull request to
`erikb-lab/stadiacast-esp32`. Nothing here restricts work on the fork itself.

1. Base the branch on a fresh `upstream/main`, never on the fork's `main` or on
   a branch derived from it:
   `git fetch https://github.com/erikb-lab/stadiacast-esp32 '+refs/heads/*:refs/remotes/upstream/*'`
   then `git checkout -b <branch> upstream/main`.
2. Bring over only the change's own diff, for the files it needs
   (`git diff <before> <after> -- <files> | git apply -3`, or `git cherry-pick`
   of commits that contain nothing else).
3. Before pushing, check `git diff upstream/main` contains no fork-only content:
   - this `CLAUDE.md`;
   - links or URLs pointing to the fork (`SerjTargarien`,
     `serjtargarien.github.io`), e.g. in `README.md`, `web/index.html`, or
     `OTA_DEFAULT_GITHUB_URL` in `main/ota_updater.h`;
   - the fork's version numbers (`PROJECT_VER` in `CMakeLists.txt`, README
     release file names): leave the version to the maintainer unless the user
     explicitly asks for a bump in that pull request.
4. Check it merges cleanly with `upstream/main` and with upstream's open pull
   requests (`'+refs/pull/*/head:refs/remotes/upstream-pr/*'`).
5. Push the branch to `origin` and give the user the compare link
   (`https://github.com/erikb-lab/stadiacast-esp32/compare/main...SerjTargarien:stadiacast-esp32:<branch>?expand=1`)
   with a suggested title and description. The user opens the pull request;
   do not open, comment on, or push to anything in `erikb-lab/stadiacast-esp32`
   unless the user asks.
6. Keep a pull request's head branch until upstream merges or closes it:
   deleting it closes the pull request, pushing to it updates it.

## Not restricted

- Committing to, and merging pull requests into, the fork's `main` (fork-only
  changes included), following the user's process below.
- Fetching or reading upstream, and merging `upstream/main` into the fork's
  `main` to stay in sync (on conflicts in fork-only lines, keep the fork's).
- Using a change that is already on the fork's `main` as the source for an
  upstream branch, as long as steps 1–3 are followed.

## The user's process for the fork

- Firmware changes are tested on the user's dongles from a branch build
  (Actions → "Build Firmware & Deploy Web Flasher" → Run workflow on the
  branch) before the pull request into the fork's `main` is merged, unless the
  user says a change is risk-free and can be merged first.
- Pull requests into the fork's `main` are squash-merged.
