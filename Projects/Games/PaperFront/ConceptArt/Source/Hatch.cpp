// Pen-stroke renderer for the concept art. Reads tone, normals, depth and ids, and traces ink strokes over them.
// Usage: Hatch in.raw out.raw   (written and read by hatch.py)
// in:  int32 w,h,layers,seed; float spacing,width,wobble,outline; then float planes [h*w]:
//      tone, nx, ny, nz (camera space), depth, id, edgeWeight, upx, upy, upz (one axis per pixel for the stroke direction)
// out: float ink coverage [2h*2w]
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <random>
#include <vector>
using std::vector;
struct Pt { float x, y, w; };
static int W, H, S = 2, WW, HH;
static float Hash(int x, int y, int s)
{
	uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(s) * 2246822519u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return float((h ^ (h >> 16)) & 0xffffff) / 16777215.f;
}
static float Noise(float x, float y, int s)
{
	int ix = int(floorf(x)), iy = int(floorf(y)); float fx = x - ix, fy = y - iy;
	fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
	float a = Hash(ix, iy, s), b = Hash(ix + 1, iy, s), c = Hash(ix, iy + 1, s), d = Hash(ix + 1, iy + 1, s);
	return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}
static float Bil(const vector<float>& p, float x, float y)
{
	x = std::clamp(x, 0.f, W - 1.001f); y = std::clamp(y, 0.f, H - 1.001f);
	int ix = int(x), iy = int(y); float fx = x - ix, fy = y - iy; const float* q = &p[size_t(iy) * W + ix];
	return (q[0] * (1 - fx) + q[1] * fx) * (1 - fy) + (q[W] * (1 - fx) + q[W + 1] * fx) * fy;
}
static void Blur(vector<float>& p, int r, int passes)
{
	vector<float> t(p.size());
	for (int k = 0; k < passes; k++) {
		for (int y = 0; y < H; y++) { double s = 0; auto at = [&](int x) { return p[size_t(y) * W + std::clamp(x, 0, W - 1)]; };
			for (int i = -r; i <= r; i++) s += at(i);
			for (int x = 0; x < W; x++) { t[size_t(y) * W + x] = float(s / (2 * r + 1)); s += at(x + r + 1) - at(x - r); } }
		for (int x = 0; x < W; x++) { double s = 0; auto at = [&](int y) { return t[size_t(std::clamp(y, 0, H - 1)) * W + x]; };
			for (int i = -r; i <= r; i++) s += at(i);
			for (int y = 0; y < H; y++) { p[size_t(y) * W + x] = float(s / (2 * r + 1)); s += at(y + r + 1) - at(y - r); } }
	}
}
int main(int argc, char** argv)
{
	if (argc < 3) return 1;
	FILE* f = fopen(argv[1], "rb"); if (!f) return 2;
	int hd[4]; float pr[4]; fread(hd, 4, 4, f); fread(pr, 4, 4, f);
	W = hd[0]; H = hd[1]; WW = W * S; HH = H * S; int layers = hd[2], seed = hd[3];
	size_t N = size_t(W) * H; vector<vector<float>> P(10, vector<float>(N));
	for (auto& p : P) fread(p.data(), 4, N, f); fclose(f);
	auto &tone = P[0], &nx = P[1], &ny = P[2], &nz = P[3], &dep = P[4], &id = P[5], &ew = P[6];
	// Outlines: jumps in depth, creases in the normals, and borders between objects.
	vector<float> edge(N, 0.f), hard(N, 0.f);
	for (int y = 1; y < H - 1; y++) for (int x = 1; x < W - 1; x++) {
		size_t i = size_t(y) * W + x; float z = dep[i], e = 0, g = 0;
		for (int k = 0; k < 4; k++) {
			static const int dx[] = {1, 0, 1, 1}, dy[] = {0, 1, 1, -1};
			size_t a = i + dx[k] + ptrdiff_t(dy[k]) * W, b = i - dx[k] - ptrdiff_t(dy[k]) * W;
			float m = std::min({z, dep[a], dep[b]});
			float dd = fabsf(dep[a] + dep[b] - 2 * z) / m;
			float nn = 1 - (nx[a] * nx[b] + ny[a] * ny[b] + nz[a] * nz[b]);
			g = std::max(g, std::clamp((dd - .03f) / .05f, 0.f, 1.f));
			e = std::max(e, std::clamp((nn - .45f) / .6f, 0.f, 1.f) * .65f);
			if (id[a] != id[b]) e = std::max(e, .7f);
		}
		hard[i] = g; edge[i] = std::max(e, g) * ew[i];
	}
	// Stroke direction: around the form, smoothed as a double angle.
	vector<float> c2(N), s2(N);
	for (size_t i = 0; i < N; i++) {
		float ax = P[7][i], ay = P[8][i], az = P[9][i];
		float tx = ny[i] * az - nz[i] * ay, ty = nz[i] * ax - nx[i] * az, tz = nx[i] * ay - ny[i] * ax;
		float l3 = sqrtf(tx * tx + ty * ty + tz * tz), l = sqrtf(tx * tx + ty * ty) + 1e-6f;
		float cx = tx / l, cy = -ty / l, w = std::min(1.f, l3 * 1.5f) * std::min(1.f, l / (l3 + 1e-6f) * 2);
		c2[i] = (cx * cx - cy * cy) * w + (1 - w) * 0.35f; s2[i] = 2 * cx * cy * w - (1 - w) * 0.5f;
	}
	Blur(c2, 5, 2); Blur(s2, 5, 2);
	vector<float> ink(size_t(WW) * HH, 0.f);
	auto Dab = [&](float x, float y, float r, float a) {
		int x0 = std::max(0, int(x - r - 1)), x1 = std::min(WW - 1, int(x + r + 2)), y0 = std::max(0, int(y - r - 1)), y1 = std::min(HH - 1, int(y + r + 2));
		for (int j = y0; j <= y1; j++) for (int i = x0; i <= x1; i++) {
			float d = sqrtf((i - x) * (i - x) + (j - y) * (j - y)), c = std::clamp(r - d + .5f, 0.f, 1.f) * a;
			float& q = ink[size_t(j) * WW + i]; q = std::max(q, c); }
	};
	std::mt19937 rng(seed); auto U = [&] { return float(rng() & 0xffffff) / 16777216.f; };
	const float thr[] = {.86f, .58f, .36f, .2f, .1f}, rot[] = {0.f, .95f, -.8f, 1.5f, .45f};
	vector<vector<float>> done;
	for (int L = 0; L < layers; L++) {
		vector<uint8_t> near_(N, 0), mid(N, 0); // Marked around finished strokes, at input resolution.
		auto Dir = [&](float x, float y, float& dx, float& dy) {
			float a = .5f * atan2f(Bil(s2, x, y), Bil(c2, x, y)) + rot[L] + (Noise(x / 60, y / 60, seed + L) - .5f) * .3f * pr[2];
			dx = cosf(a); dy = sinf(a); };
		auto Dark = [&](float x, float y) { return std::clamp((thr[L] - Bil(tone, x, y)) / (L == 0 ? .75f : .4f), -1.f, 1.f); };
		auto Sep = [&](float d) { return pr[0] * (1.5f - .95f * powf(std::max(d, 0.f), .7f)) * (L > 1 ? 1.15f : 1.f); };
		auto In = [&](float x, float y) { return x >= 1 && y >= 1 && x < W - 2 && y < H - 2; };
		auto Ix = [&](float x, float y) { return size_t(y + .5f) * W + size_t(x + .5f); };
		std::deque<Pt> q; vector<Pt> seeds;
		for (float y = 1; y < H - 2; y += 3) for (float x = 1; x < W - 2; x += 3) seeds.push_back({x + U() * 2, y + U() * 2, 0});
		std::shuffle(seeds.begin(), seeds.end(), rng); size_t si = 0;
		while (true) {
			Pt s; if (!q.empty()) { s = q.front(); q.pop_front(); } else if (si < seeds.size()) s = seeds[si++]; else break;
			if (!In(s.x, s.y) || near_[Ix(s.x, s.y)] || Dark(s.x, s.y) <= 0) continue;
			float sid = id[Ix(s.x, s.y)], dk = Dark(s.x, s.y), maxL = (22 + 70 * U()) * (pr[0] / 5) * (L ? .75f : 1.f);
			vector<Pt> path[2];
			for (int k = 0; k < 2; k++) {
				float x = s.x, y = s.y, px, py; Dir(x, y, px, py); if (k) { px = -px; py = -py; }
				float z = dep[Ix(x, y)];
				for (float len = 0; len < maxL; len += 1) {
					float dx, dy; Dir(x, y, dx, dy); if (dx * px + dy * py < 0) { dx = -dx; dy = -dy; }
					if (dx * px + dy * py < .85f) break;
					x += dx; y += dy; px = dx; py = dy;
					if (!In(x, y)) break; size_t i = Ix(x, y);
					if (mid[i] || id[i] != sid || fabsf(dep[i] - z) / std::min(z, dep[i]) > .06f) break;
					float d = Dark(x, y); if (d < -.02f) break;
					z = dep[i]; path[k].push_back({x, y, d});
				}
			}
			vector<Pt> st(path[1].rbegin(), path[1].rend()); st.push_back({s.x, s.y, dk}); st.insert(st.end(), path[0].begin(), path[0].end());
			if (st.size() < 5) continue;
			size_t n = st.size(); float ph = U() * 1000, amp = pr[2] * .7f, press = .8f + .4f * U(), alpha = .78f + .22f * U();
			for (size_t i = 0; i < n; i++) {
				const Pt& p = st[i]; float sep = Sep(p.w); int r = int(sep + 1), cx = int(p.x + .5f), cy = int(p.y + .5f);
				for (int j = -r; j <= r; j++) for (int k = -r; k <= r; k++) { int xx = cx + k, yy = cy + j;
					if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue; float d = sqrtf(float(j * j + k * k)); size_t m = size_t(yy) * W + xx;
					if (d < sep * .93f) near_[m] = 1; if (d < sep * .55f) mid[m] = 1; }
				if (i % 6 == 3) { float dx, dy; Dir(p.x, p.y, dx, dy); q.push_back({p.x - dy * sep, p.y + dx * sep, 0}); q.push_back({p.x + dy * sep, p.y - dx * sep, 0}); }
				// Draw with a tapered, slightly shaking hand.
				float t = float(i), taper = std::min({1.f, (t + 2) / 7, (float(n) - t + 1) / 10});
				float w = pr[1] * (.45f + .75f * std::max(p.w, 0.f)) * press * taper * (.8f + .4f * Noise(ph, t / 9, seed));
				const Pt& nxp = st[std::min(i + 1, n - 1)];
				for (int k = 0; k < 3; k++) { float u = k / 3.f, tt = t + u;
					float jx = (Noise(ph, tt / 16, 3) - .5f) * 2 * amp, jy = (Noise(ph, tt / 16, 4) - .5f) * 2 * amp;
					Dab((p.x + (nxp.x - p.x) * u + jx + .5f) * S, (p.y + (nxp.y - p.y) * u + jy + .5f) * S, std::max(w * S * .5f, .35f), alpha * std::min(1.f, .55f + w * .5f)); }
			}
		}
	}
	// Outlines are pulled a little out of place, twice, so they read as drawn by hand.
	vector<float> fat = edge, soft = hard; Blur(fat, 1, 1); Blur(soft, 2, 1);
	for (int y = 0; y < HH; y++) for (int x = 0; x < WW; x++) {
		float fx = float(x) / S - .25f, fy = float(y) / S - .25f, a = 0;
		for (int k = 0; k < 2; k++) {
			float jx = (Noise(fx / 22, fy / 22, 11 + k) - .5f) * 3.2f * pr[2], jy = (Noise(fx / 22, fy / 22, 21 + k) - .5f) * 3.2f * pr[2];
			float v = std::max(Bil(fat, fx + jx, fy + jy) * 1.9f, Bil(soft, fx + jx, fy + jy) * 1.6f * Bil(ew, fx, fy)) * pr[3];
			float pen = .55f + .75f * Noise(fx / 35, fy / 35, 31 + k); if (k) pen = pen - .35f;
			a = std::max(a, std::clamp((v * pen - .3f) * 2.4f, 0.f, 1.f) * (k ? .6f : .95f)); }
		float& q = ink[size_t(y) * WW + x]; q = std::max(q, a);
	}
	f = fopen(argv[2], "wb"); fwrite(ink.data(), 4, ink.size(), f); fclose(f);
	return 0;
}
