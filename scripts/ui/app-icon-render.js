// Renders docs/ui/logo/app-icon.svg at the icon sizes (Playwright Chromium):
//   node scripts/ui/app-icon-render.js docs/ui/logo/app-icon.svg OUTDIR
// then Pillow packs OUTDIR/icon-*.png into src/AndroDos.Desktop/Assets/AndroDos.ico
// (sizes 16 20 24 32 40 48 64 96 128 256). Used by the app and its Setup.
const { chromium } = require('playwright');
const fs = require('fs');
(async () => {
  const svg = fs.readFileSync(process.argv[2], 'utf8');
  const browser = await chromium.launch();
  const page = await browser.newPage({ deviceScaleFactor: 1 });
  for (const s of [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]) {
    await page.setViewportSize({ width: s, height: s });
    await page.setContent(`<html><body style="margin:0;background:transparent">${svg.replace(/width="256" height="256"/, `width="${s}" height="${s}"`)}</body></html>`);
    await page.screenshot({ path: `${process.argv[3]}/icon-${s}.png`, omitBackground: true, clip: { x: 0, y: 0, width: s, height: s } });
  }
  await browser.close();
})();
