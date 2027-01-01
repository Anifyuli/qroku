#!/bin/sh
# Upload a release to OBS (home:shukaku/qroku): the tag's tarball plus the
# spec, .dsc and debian/ from it. Needs a working osc login.
# Usage: packaging/obs-upload.sh v0.1.1
set -eu
tag=$1
version=${tag#v}
project=${OBS_PROJECT:-home:shukaku}
repo=$(git rev-parse --show-toplevel)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cd "$work"
osc checkout -q "$project" qroku
cd "$project/qroku"
rm -f qroku-*.tar.gz debian.tar.gz
git -C "$repo" archive --prefix="qroku-$version/" -o "$PWD/qroku-$version.tar.gz" "$tag"
git -C "$repo" archive "$tag" packaging | tar -x
mv packaging/qroku.spec packaging/qroku.dsc packaging/qroku-rpmlintrc .
tar -C packaging -czf debian.tar.gz debian
rm -rf packaging
osc addremove -q
osc commit -q -m "Update to $version"
