// Bump this version whenever any SHELL_FILES content changes - the browser
// only checks sw.js itself byte-for-byte to decide whether an update is
// even available, so an unchanged CACHE_NAME here means a stale app.js/
// index.html stays cached forever on returning devices, however many times
// the Lambda gets redeployed.
const CACHE_NAME = "central-heating-shell-v9";
const SHELL_FILES = [
  // The toad images are inlined as base64 data: URIs directly in
  // index.html ("./" below) rather than served as separate files - see its
  // <img src="data:image/webp;base64,...">. This sidesteps API Gateway's
  // REST-API binary-content gotcha (see apigateway.tf's
  // binary_media_types) entirely for these two, rather than depending on
  // that Terraform change having actually been applied yet.
  "./",
  "app.js",
  "manifest.json",
  "icons/icon-192.png",
  "icons/icon-512.png",
];

self.addEventListener("install", (event) => {
  event.waitUntil(caches.open(CACHE_NAME).then((cache) => cache.addAll(SHELL_FILES)));
  self.skipWaiting();
});

self.addEventListener("activate", (event) => {
  event.waitUntil(
    caches
      .keys()
      .then((keys) => Promise.all(keys.filter((key) => key !== CACHE_NAME).map((key) => caches.delete(key))))
  );
  self.clients.claim();
});

self.addEventListener("fetch", (event) => {
  // The status/desired-state API calls must always hit the network - only
  // the static shell itself is cache-first.
  if (event.request.method !== "GET" || event.request.url.includes("/status/") || event.request.url.includes("/desired-state")) {
    return;
  }
  event.respondWith(caches.match(event.request).then((cached) => cached || fetch(event.request)));
});
