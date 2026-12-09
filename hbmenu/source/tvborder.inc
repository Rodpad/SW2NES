// Preload all available TV textures while the browser or game is running.
// Decoding stays on the worker; a single decoded image waits for GPU upload.
static gfx::Image* tvBorderImages[TV_BORDER_COUNT] = {};
static std::atomic<bool> tvBorderUploaded[TV_BORDER_COUNT]{};
static Thread tvBorderThread;
static bool tvBorderThreadMade = false;
static std::atomic<bool> tvBorderStop{false};
static std::atomic<int> tvBorderWanted{0};
static std::mutex tvBorderMutex;
static int tvBorderReady = 0;
static std::vector<uint32_t> tvBorderPixels;

static void tvBorderWorker(void*) {
  while (!tvBorderStop.load()) {
    bool waiting;
    { std::lock_guard<std::mutex> lock(tvBorderMutex); waiting = tvBorderReady != 0; }
    if (waiting) { svcSleepThread(10000000); continue; }
    const int wanted = tvBorderWanted.load();
    int selected = wanted > 0 && wanted < TV_BORDER_COUNT && !tvBorderUploaded[wanted].load() ? wanted : 0;
    if (!selected) for (int id : TV_BORDER_ORDER) if (id && !tvBorderUploaded[id].load()) { selected = id; break; }
    if (!selected) { svcSleepThread(10000000); continue; }
    char path[64]; snprintf(path, sizeof path, "romfs:/tv-borders/%02d.png", selected);
    int w = 0, h = 0, components = 0;
    unsigned char* source = stbi_load(path, &w, &h, &components, 4);
    if (!source) { svcSleepThread(100000000); continue; }
    if (w == gfx::SCREEN_W * 2 && h == gfx::SCREEN_H * 2) {
      std::vector<uint32_t> reduced((size_t)gfx::SCREEN_W * gfx::SCREEN_H);
      bool cancelled = false;
      for (int y = 0; y < gfx::SCREEN_H; y++) {
        if ((y & 31) == 0 && (tvBorderStop.load())) { cancelled = true; break; }
        for (int x = 0; x < gfx::SCREEN_W; x++) {
          unsigned alpha = 0, red = 0, green = 0, blue = 0;
          for (int dy = 0; dy < 2; dy++) for (int dx = 0; dx < 2; dx++) {
            const unsigned char* px = source + ((size_t)(y * 2 + dy) * w + x * 2 + dx) * 4;
            const unsigned a = px[3]; alpha += a; red += px[0] * a; green += px[1] * a; blue += px[2] * a;
          }
          const unsigned a = (alpha + 2) / 4;
          const unsigned r = alpha ? (red + alpha / 2) / alpha : 0;
          const unsigned g = alpha ? (green + alpha / 2) / alpha : 0;
          const unsigned b = alpha ? (blue + alpha / 2) / alpha : 0;
          reduced[(size_t)y * gfx::SCREEN_W + x] = r | (g << 8) | (b << 16) | (a << 24);
        }
      }
      if (!cancelled && !tvBorderStop.load()) {
        std::lock_guard<std::mutex> lock(tvBorderMutex);
        tvBorderPixels.swap(reduced);
        tvBorderReady = selected;
      }
    }
    stbi_image_free(source);
  }
}
static void pollTvBorder() {
  const int selected = requestedTvBorder();
  tvBorderWanted.store(selected);
  if (!tvBorderThreadMade) {
    Result rc = threadCreate(&tvBorderThread, tvBorderWorker, nullptr, nullptr, 512 * 1024, 0x3B, -2);
    if (R_SUCCEEDED(rc)) {
      rc = threadStart(&tvBorderThread);
      if (R_SUCCEEDED(rc)) tvBorderThreadMade = true;
      else threadClose(&tvBorderThread);
    }
  }
  int ready = 0;
  std::vector<uint32_t> pixels;
  {
    std::lock_guard<std::mutex> lock(tvBorderMutex);
    if (tvBorderReady) { ready = tvBorderReady; tvBorderUploaded[ready].store(true); tvBorderReady = 0; pixels.swap(tvBorderPixels); }
  }
  if (ready && !pixels.empty()) {
    gfx::Image* image = gfx::imageCreate(gfx::SCREEN_W, gfx::SCREEN_H);
    gfx::imageUpload(image, pixels.data());
    tvBorderImages[ready] = image;
    tvBorderUploaded[ready].store(true);
  }
  if (selected > 0 && selected < TV_BORDER_COUNT && tvBorderImages[selected] && pendingTvBorder >= 0) {
    pendingTvBorder = -1;
    activateTvBorder(selected);
    borderPictureChanged();
    if (mode != "cycle" && mode != "menu" && mode != "settings") saveSettings();
  }
}
// Called before the picture (underPicture) and after it; each border draws in one of the two.
static void drawTvBorder(bool underPicture) {
  if (tvBorderUnderPicture(tvBorder) != underPicture) return;
  if (tvBorderVisible && tvBorder > 0 && tvBorder < TV_BORDER_COUNT && tvBorderImages[tvBorder]) {
    gfx::imageDraw(tvBorderImages[tvBorder], 0, 0, gfx::SCREEN_W / UI_SCALE, gfx::SCREEN_H / UI_SCALE);
    if (underPicture) {
      // Shelf TVs: cover each painted screen hole with pure black (drawn over the
      // unmodified image), measured in its 3840x2160 coordinates, with its corner radius.
      struct Hole { float x, y, w, h, radius; };
      static const Hole holes[] = {
        {976, 212, 1888, 1425, 24}, {976, 212, 1888, 1425, 24}, {979, 204, 1882, 1419, 24},  // black: narrowed below
        {946, 226, 1948, 1464, 30}, {976, 228, 1888, 1421, 24}, {976, 248, 1888, 1421, 24}
      };
      const float k = (float)gfx::UI_W / 3840;
      if (tvBorder == 28) {
        // Shelf TV (black): its window is wider than 4:3. Narrow it by 46 px a side with
        // copies of the TV's own frame from the same image: the case band left/right of
        // the window is widened, and the groove, lip and window edge are moved inward.
        auto part = [&](float sx, float sw, float dx, float dw) {
          const float y0 = 100, y1 = 1720;
          gfx::imageDrawPart(tvBorderImages[tvBorder], dx * k, y0 * k, dw * k, (y1 - y0) * k,
                             sx / 3840, y0 / 2160, (sx + sw) / 3840, y1 / 2160);
        };
        const float d = 46;
        part(864, 32, 864, 32 + d);  part(896, 64, 896 + d, 64);         // left
        part(2944, 32, 2944 - d, 32 + d);  part(2880, 64, 2880 - d, 64);  // right
      }
      const Hole& h = holes[tvBorder - 26];
      gfx::rect(h.x * k, h.y * k, h.w * k, h.h * k, gfx::Color{0, 0, 0, 1}, h.radius * k);
    }
  }
}
static void stopTvBorderWorker() {
  if (tvBorderThreadMade) { tvBorderStop.store(true); threadWaitForExit(&tvBorderThread); threadClose(&tvBorderThread); tvBorderThreadMade = false; }
  for (gfx::Image*& image : tvBorderImages) if (image) { gfx::imageDestroy(image); image = nullptr; }
}
