# Releasing zweipunkt

A release has an archive for macOS on arm64 and one for Linux on x86_64, each with an archive of the source code that
the licences of its libraries ask for. `Meta/package-zweipunkt.py` makes both.

The branch `zweipunkt` is based on the tag of a release of Ladybird, not on its `master`. A release branch of Ladybird
leaves `master` some days before the tag, so the branch can need changes to code that only `master` has.

`tools/release-server.py` of [ladybird.el](https://github.com/dakra/ladybird.el) does this from a Mac, with a Linux
machine that it reaches with ssh, and its `--help` names the steps. It needs no pushed commit. What it leaves to you is
a new `ZWEIPUNKT_VERSION`, the commits and the release itself, for which it prints the commands.

By hand, for a newer release of Ladybird, before the numbered steps:

```bash
git fetch https://github.com/LadybirdBrowser/ladybird tag OLD_TAG tag NEW_TAG
git rebase --onto NEW_TAG OLD_TAG zweipunkt
```

Then set `ZWEIPUNKT_LADYBIRD_VERSION` and `ZWEIPUNKT_LADYBIRD_DATE` in `Libraries/LibWebView/ZweipunktVersion.h`, build
with `./Meta/ladybird.py build`, as `ninja` alone does not update the libraries of vcpkg, and run the tests.

1. Set `ZWEIPUNKT_VERSION` in `Libraries/LibWebView/ZweipunktVersion.h`, and push the commit that is to be released.

2. Clone that commit into a new directory on each system. The programs contain the path of the directory, so use one
   that names nobody, such as `/private/tmp/zweipunkt`. A build takes about 20 GB.

3. Build on macOS:

   ```bash
   export CARGO_HOME="$PWD/Build/cargo"
   ./Meta/ladybird.py vcpkg --preset Distribution
   cmake --preset Distribution -C UI/Zweipunkt/standalone.cmake
   ninja -C Build/distribution zweipunkt third_party_sources
   ./Meta/package-zweipunkt.py --sources Build/distribution Build
   ```

   The programs contain the path of `CARGO_HOME` too. `UI/Zweipunkt/standalone.cmake` says what to do when Homebrew has
   a Rust.

4. Build on Linux, with the same commands, but without `CARGO_HOME`, in a container. The image has to be new, as Ubuntu
   removes the source code of versions that it replaced:

   ```bash
   tar -c rust-toolchain.toml Meta/Docker/ci Meta/install-make.sh UI/Zweipunkt/Dockerfile |
       docker build --pull --no-cache -t zweipunkt-builder -f UI/Zweipunkt/Dockerfile -
   docker run --rm -it -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/zweipunkt" -w /zweipunkt zweipunkt-builder
   ```

5. Unpack both archives somewhere else and run `tools/checks/run.sh` of ladybird.el with them, `LADYBIRD` being the path
   of `bin/zweipunkt`.

6. Make the release from a directory with the four archives. `COMMIT` is the full hash, and the notes name the release of
   Ladybird that `zweipunkt --version` prints:

   ```bash
   sha256sum zweipunkt-VERSION-* > SHA256SUMS
   gh release create vVERSION --repo dakra/zweipunkt --target COMMIT zweipunkt-VERSION-* SHA256SUMS
   ```
