# TX/OS website

A hand-written, mid-2000s-style Web 2.0 project site for TX/OS. No build step,
no frameworks, no external fonts or scripts.

## Preview

Open `index.html` directly in a browser, or serve the folder:

```sh
py -m http.server 8765 --bind 127.0.0.1
```

Then visit <http://127.0.0.1:8765/>.

`tools/responsive-preview.html` loads the page in 390 px and 768 px iframes
when served over HTTP.

## Files

```
index.html                 the whole page
assets/css/style.css      layout, type and the restrained 2000s skin
assets/js/site.js         lightbox and copy buttons
assets/img/               logo, white footer logo, favicon, social image
tools/make-assets.py      regenerates the image assets from the source logo
tools/responsive-preview.html
```

## Editing

- Colours and spacing live at the top of `assets/css/style.css` in `:root`.
- The page is 980 px wide at desktop sizes and collapses to one column at
  900 px, with a further phone layout at 720 px.
- Screenshot previews are HTML terminal mockups, not images. Each `.shot`
  button clones its `.terminal` into the lightbox.
- The copy button selects the code block automatically if the browser
  refuses clipboard access.

## Image assets

The source logo is read from
`C:\Users\BYTEWAVE\Downloads\Telegram Desktop\logosite.png`. To regenerate the
site images after changing it:

```sh
py txos-site/tools/make-assets.py
```

This writes `txos-logo.png`, `txos-logo-white.png`, `favicon.png` and
`og-image.png`.

## Before publishing

- Point `og:image` and `twitter:image` at absolute URLs once the site has a
  real domain. They are relative paths right now, which works locally but not
  in every social preview crawler.
- Update the GitHub, release and email links if any of them change.
- The download buttons currently point at
  `https://github.com/BYTEWAVE47/TX-OS/releases`. Swap in a direct package
  URL if you publish one.
