# Ciao download website

A small static site using Ciao's existing icon, a compact layout inspired by
7-Zip, and live GitHub release data. No framework, dependencies, tokens or
build step are needed.

## Deploy to Vercel

Import `overlytiwa/Ciao` in Vercel. Keep **Root Directory** at the repository
root and choose **Other** for the framework. The root `vercel.json` skips
installation/building and serves only `website/`.

Do not set the Root Directory to `website`: the deployment configuration is
in the repository root. The Windows app's source/build files are not served.

## Releases

The browser requests GitHub's `/releases/latest` endpoint on every page load.
The version, publication date, uploaded assets, sizes, release notes and recent
release sidebar are updated without redeploying the website. There is no
hard-coded current version. Prereleases and drafts are excluded. If a named
asset is absent in a future release, its download group is hidden.

Without JavaScript, or when GitHub's API is unavailable/rate-limited, the
download links use GitHub's `releases/latest/download/...` redirects. The
page does not claim a cached version is current. GitHub's public API applies
its normal unauthenticated limits; no credentials are shipped to browsers.

## Code signing policy

The page includes SignPath attribution, maintainer roles and a privacy section.
It describes the application as pending and the current releases as unsigned.
After SignPath approves the project and a release is genuinely signed, update
that status in `index.html`. Do not imply approval or signed downloads early.

## Local checks

Run `node --test website/tests/releases.test.mjs` from the repository root.
Serve `website/` with any static HTTP server to preview it in a browser.

`website/assets/Ciao.svg` is an unchanged copy of `ciao/assets/Ciao.svg`; it
retains the original artwork's CC BY-NC 4.0 licence.
