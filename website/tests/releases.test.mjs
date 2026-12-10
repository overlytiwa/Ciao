// SPDX-License-Identifier: GPL-3.0-or-later
import test from 'node:test';
import assert from 'node:assert/strict';
import { releaseDetails, fetchReleaseJSON } from '../releases.mjs';

const fixture = {
  tag_name: 'v9.8.7', draft: false, prerelease: false,
  published_at: '2030-01-02T23:45:00Z',
  html_url: 'https://github.com/overlytiwa/Ciao/releases/tag/v9.8.7',
  assets: [
    { name: 'CiaoSetup.exe', state: 'uploaded', size: 83315426,
      browser_download_url: 'https://github.com/overlytiwa/Ciao/releases/download/v9.8.7/CiaoSetup.exe' },
    { name: 'Ciao.exe', state: 'new', size: 100,
      browser_download_url: 'https://github.com/overlytiwa/Ciao/releases/download/v9.8.7/Ciao.exe' }
  ]
};

test('a future release supplies its own version, UTC date, download and size', () => {
  const result = releaseDetails(fixture);
  assert.equal(result.version, '9.8.7');
  assert.equal(result.date, '2030-01-02');
  assert.deepEqual(result.assets.get('CiaoSetup.exe'), {
    url: fixture.assets[0].browser_download_url, size: '83.3 MB'
  });
  assert.equal(result.assets.has('Ciao.exe'), false);
  assert.equal(result.assets.has('Ciao-source.zip'), false);
});

test('drafts and prereleases cannot be presented as stable releases', () => {
  assert.throws(() => releaseDetails({ ...fixture, prerelease: true }));
  assert.throws(() => releaseDetails({ ...fixture, draft: true }));
  assert.throws(() => releaseDetails({ ...fixture, tag_name: '' }));
});

test('download metadata cannot supply script links or links to another repository', () => {
  for (const url of ['javascript:alert(1)', 'https://example.com/Ciao.exe',
    'https://github.com/another/project/releases/download/v1/Ciao.exe',
    'https://github.com:8443/overlytiwa/Ciao/releases/download/v1/Ciao.exe']) {
    const result = releaseDetails({ ...fixture, assets: [{ ...fixture.assets[0], browser_download_url: url }] });
    assert.equal(result.assets.size, 0);
  }
  assert.throws(() => releaseDetails({ ...fixture, html_url: 'javascript:alert(1)' }));
});

test('missing dates and invalid sizes do not produce fabricated release metadata', () => {
  const result = releaseDetails({ ...fixture, published_at: null,
    assets: [{ ...fixture.assets[0], size: -1 }] });
  assert.equal(result.date, '');
  assert.equal(result.assets.get('CiaoSetup.exe').size, '\u2014');
});

test('rate limiting and network errors reject so the page can preserve fallback links', async () => {
  await assert.rejects(fetchReleaseJSON('https://api.github.com/test', async () => ({ ok: false, status: 403 })), /403/);
  await assert.rejects(fetchReleaseJSON('https://api.github.com/test', async () => { throw new Error('Offline'); }), /Offline/);
  const response = await fetchReleaseJSON('https://api.github.com/test', async () => ({ ok: true, json: async () => fixture }));
  assert.deepEqual(response, fixture);
});
