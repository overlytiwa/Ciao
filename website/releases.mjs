// SPDX-License-Identifier: GPL-3.0-or-later
const repository = 'overlytiwa/Ciao';
const releasesURL = `https://github.com/${repository}/releases`;
const apiURL = `https://api.github.com/repos/${repository}/releases`;

function trustedURL(value, prefix) {
  try {
    const url = new URL(value);
    return url.protocol === 'https:' && url.hostname === 'github.com' &&
      !url.username && !url.password && !url.port && url.pathname.startsWith(prefix)
      ? url.href : null;
  } catch { return null; }
}

export function formatSize(bytes) {
  if (!Number.isFinite(bytes) || bytes < 0) return '\u2014';
  if (bytes < 1000) return `${bytes} B`;
  if (bytes < 1000000) return `${(bytes / 1000).toFixed(1)} KB`;
  return `${(bytes / 1000000).toFixed(1)} MB`;
}

export function releaseDetails(release) {
  if (!release || release.draft || release.prerelease || typeof release.tag_name !== 'string' || !release.tag_name.trim()) {
    throw new Error('No stable release available');
  }
  const url = trustedURL(release.html_url, `/${repository}/releases/tag/`);
  if (!url) throw new Error('Invalid release link');
  const date = new Date(release.published_at);
  const published = typeof release.published_at === 'string' && Number.isFinite(date.getTime())
    ? date.toISOString().slice(0, 10) : '';
  const assets = new Map();
  for (const asset of Array.isArray(release.assets) ? release.assets : []) {
    const assetURL = trustedURL(asset.browser_download_url, `/${repository}/releases/download/`);
    if (asset.state === 'uploaded' && typeof asset.name === 'string' && assetURL) {
      assets.set(asset.name, { url: assetURL, size: formatSize(asset.size) });
    }
  }
  return { tag: release.tag_name, version: release.tag_name.replace(/^v(?=\d)/, ''), date: published, url, assets };
}

export async function fetchReleaseJSON(url, fetcher = fetch) {
  const response = await fetcher(url, {
    headers: { Accept: 'application/vnd.github+json' },
    signal: AbortSignal.timeout(10000)
  });
  if (!response.ok) throw new Error(`GitHub returned ${response.status}`);
  return response.json();
}

function newsItem(release) {
  const item = document.createElement('article');
  item.className = 'news-item';
  const heading = document.createElement('h2');
  heading.className = 'news-heading';
  const name = document.createElement('span');
  name.textContent = `Ciao ${release.version}`;
  heading.append(name);
  if (release.date) {
    const date = document.createElement('time');
    date.dateTime = release.date;
    date.textContent = release.date;
    heading.append(date);
  }
  const body = document.createElement('p');
  const link = document.createElement('a');
  link.href = release.url;
  link.textContent = `Ciao ${release.version}`;
  body.append(link);
  item.append(heading, body);
  return item;
}

function showLatest(release) {
  for (const node of document.querySelectorAll('[data-version]')) node.textContent = release.version;
  for (const node of document.querySelectorAll('[data-release-date]')) node.textContent = release.date ? ` (${release.date})` : '';
  for (const node of document.querySelectorAll('[data-release-link]')) node.href = release.url;
  for (const node of document.querySelectorAll('[data-asset]')) {
    const asset = release.assets.get(node.dataset.asset);
    node.href = asset ? asset.url : release.url;
  }
  for (const node of document.querySelectorAll('[data-size]')) {
    node.textContent = release.assets.get(node.dataset.size)?.size || '\u2014';
  }
  for (const group of document.querySelectorAll('[data-download-group]')) {
    group.hidden = !release.assets.has(group.dataset.downloadGroup);
  }
  document.getElementById('portable-helpers').hidden =
    !release.assets.has('direct_connection.ps1') || !release.assets.has('direct_connection.cs');
  document.getElementById('release-status').textContent = `Latest stable release: Ciao ${release.version}.`;
  document.getElementById('release-news').replaceChildren(newsItem(release));
}

export async function loadReleases() {
  let latest;
  try {
    latest = releaseDetails(await fetchReleaseJSON(`${apiURL}/latest`));
    showLatest(latest);
  } catch {
    document.getElementById('release-status').textContent =
      'Release details are unavailable right now. The download links still open the latest GitHub release.';
    return;
  }
  // Recent history is optional: a failure must not undo the latest download links.
  try {
    const history = await fetchReleaseJSON(`${apiURL}?per_page=10`);
    if (!Array.isArray(history)) return;
    const releases = [latest];
    for (const release of history) {
      try {
        const details = releaseDetails(release);
        if (!releases.some(item => item.tag === details.tag)) releases.push(details);
        if (releases.length === 2) break;
      } catch { /* Skip draft, prerelease and malformed entries. */ }
    }
    document.getElementById('release-news').replaceChildren(...releases.map(newsItem));
  } catch { /* The latest release remains usable. */ }
}

if (typeof document !== 'undefined') loadReleases();
