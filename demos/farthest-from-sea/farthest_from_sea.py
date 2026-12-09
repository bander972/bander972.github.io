# -*- coding: utf-8 -*-
"""计算一国陆域内"离海最远点"（难抵极）。
方法：栅格化陆域 -> 以海为障碍做欧氏距离变换(EDT) -> 在本国掩膜内取最大值。
法国额外对比"以整条国界为障碍"（=整国最大内切圆）的结果。
"""
import json, math, sys, time
from pathlib import Path as FsPath
import numpy as np
from matplotlib.path import Path as MplPath

sys.path.insert(0, str(FsPath(sys.executable).parent.parent.parent))

BIG = 1e12

def edt1d(f):
    """Felzenszwalb 1-D 平方欧氏距离变换，f: 障碍处为0，其余为BIG"""
    n = f.shape[0]
    d = np.empty(n)
    v = np.zeros(n, dtype=np.int64)
    z = np.empty(n + 1)
    k = 0
    v[0] = 0
    z[0] = -1e30
    z[1] = 1e30
    for q in range(1, n):
        fq = f[q] + q * q
        while True:
            p = v[k]
            s = (fq - (f[p] + p * p)) / (2.0 * (q - p))
            if s <= z[k]:
                k -= 1
            else:
                break
        k += 1
        v[k] = q
        z[k] = s
        z[k + 1] = 1e30
    k = 0
    for q in range(n):
        while z[k + 1] < q:
            k += 1
        p = v[k]
        dq = q - p
        d[q] = dq * dq + f[p]
    return d

def edt2d(obstacle):
    """obstacle: bool，True 处距离为0"""
    f = np.where(obstacle, 0.0, BIG)
    d = np.empty_like(f)
    for j in range(f.shape[1]):
        d[:, j] = edt1d(f[:, j])
    out = np.empty_like(f)
    for i in range(f.shape[0]):
        out[i, :] = edt1d(d[i, :])
    return out

def load_rings(geojson_path):
    """返回 [(name, [ring,...]), ...]，ring 为 Nx2 lon/lat 外环"""
    with open(geojson_path, encoding="utf-8") as fp:
        gj = json.load(fp)
    out = []
    for feat in gj["features"]:
        props = feat.get("properties") or {}
        name = props.get("NAME") or props.get("ADMIN") or ""
        geom = feat.get("geometry") or {}
        rings = []
        if geom.get("type") == "Polygon":
            rings.append(np.asarray(geom["coordinates"][0], dtype=float))
        elif geom.get("type") == "MultiPolygon":
            for poly in geom["coordinates"]:
                rings.append(np.asarray(poly[0], dtype=float))
        if rings:
            out.append((name, rings))
    return out

def ring_bbox(ring):
    return ring[:, 0].min(), ring[:, 1].min(), ring[:, 0].max(), ring[:, 1].max()

def intersects(b1, b2):
    return not (b1[2] < b2[0] or b1[0] > b2[2] or b1[3] < b2[1] or b1[1] > b2[3])

def rasterize(rings, xs, ys, X, Y):
    """在网格上填充 rings 覆盖的像元"""
    mask = np.zeros((len(ys), len(xs)), dtype=bool)
    res = xs[1] - xs[0]
    for ring in rings:
        bx0, by0, bx1, by1 = ring_bbox(ring)
        ix0 = max(0, int((bx0 - xs[0]) / res) - 1)
        ix1 = min(len(xs), int((bx1 - xs[0]) / res) + 2)
        iy0 = max(0, int((by0 - ys[0]) / res) - 1)
        iy1 = min(len(ys), int((by1 - ys[0]) / res) + 2)
        if ix1 <= ix0 or iy1 <= iy0:
            continue
        sub = np.column_stack([X[iy0:iy1, ix0:ix1].ravel(), Y[iy0:iy1, ix0:ix1].ravel()])
        inside = MplPath(ring).contains_points(sub).reshape(iy1 - iy0, ix1 - ix0)
        mask[iy0:iy1, ix0:ix1] |= inside
    return mask

CFG = {
    "France": dict(cn="法国", region=(-5.5, 41.0, 10.0, 51.5), buf_km=700, res_km=2.0, border=True),
    "Japan":  dict(cn="日本", region=(127.0, 24.0, 147.0, 46.0), buf_km=400, res_km=2.0, border=False),
}

def main(country):
    t0 = time.time()
    cfg = CFG[country]
    lon_min, lat_min, lon_max, lat_max = cfg["region"]
    lon0, lat0 = (lon_min + lon_max) / 2, (lat_min + lat_max) / 2
    kx = 111.32 * math.cos(math.radians(lat0))   # km / deg lon
    ky = 110.94                                    # km / deg lat
    buf = cfg["buf_km"]
    res = cfg["res_km"]

    data = load_rings("ne_50m_countries.geojson")

    def to_xy(ring):
        return np.column_stack([(ring[:, 0] - lon0) * kx, (ring[:, 1] - lat0) * ky])

    inner = (lon_min, lat_min, lon_max, lat_max)
    region_km = ((lon_min - lon0) * kx - buf, (lat_min - lat0) * ky - buf,
                 (lon_max - lon0) * kx + buf, (lat_max - lat0) * ky + buf)
    region_deg = (region_km[0] / kx + lon0, region_km[1] / ky + lat0,
                  region_km[2] / kx + lon0, region_km[3] / ky + lat0)

    land_rings, target_rings = [], []
    for name, rings in data:
        for r in rings:
            b = ring_bbox(r)
            if not intersects(b, region_deg):
                continue
            xy = to_xy(r)
            land_rings.append(xy)
            if name == country and intersects(b, inner):
                target_rings.append(xy)
    print(f"[{country}] 陆域环 {len(land_rings)} 条，本国环 {len(target_rings)} 条", flush=True)

    xs = np.arange(region_km[0], region_km[2], res)
    ys = np.arange(region_km[1], region_km[3], res)
    X, Y = np.meshgrid(xs, ys)
    print(f"[{country}] 网格 {len(ys)} x {len(xs)}，分辨率 {res} km", flush=True)

    land = rasterize(land_rings, xs, ys, X, Y)
    target = rasterize(target_rings, xs, ys, X, Y)
    print(f"[{country}] 栅格化完成 {time.time()-t0:.0f}s", flush=True)

    sea = ~land
    d2_sea = edt2d(sea)
    dist_sea = np.sqrt(d2_sea) * res
    print(f"[{country}] EDT(海) 完成 {time.time()-t0:.0f}s", flush=True)

    def argmax_in(d, m):
        dd = np.where(m, d, -1.0)
        idx = np.argmax(dd)
        iy, ix = np.unravel_index(idx, d.shape)
        x, y = xs[ix], ys[iy]
        return x, y, x / kx + lon0, y / ky + lat0, d[iy, ix]

    results = {}
    results["sea"] = argmax_in(dist_sea, target)
    print(f"[{country}] 离海最远点: ({results['sea'][2]:.3f}E, {results['sea'][3]:.3f}N), "
          f"距海 {results['sea'][4]:.1f} km", flush=True)

    if cfg["border"]:
        d2_b = edt2d(~target)          # 障碍 = 海 + 他国陆地 = 整条国界
        dist_b = np.sqrt(d2_b) * res
        results["border"] = argmax_in(dist_b, target)
        print(f"[{country}] 离任意国界最远点: ({results['border'][2]:.3f}E, {results['border'][3]:.3f}N), "
              f"距界 {results['border'][4]:.1f} km", flush=True)
    else:
        dist_b = None

    # ---------- 绘图 ----------
    from daimon_runtime import setup_plot
    setup_plot()
    import matplotlib.pyplot as plt
    from matplotlib.patches import Circle

    n_panel = 2 if cfg["border"] else 1
    fig, axes = plt.subplots(1, n_panel, figsize=(8.2 * n_panel, 8.5))
    if n_panel == 1:
        axes = [axes]

    def draw(ax, dist, pt, title, circle_label):
        dm = np.where(target, dist, np.nan)
        ax.pcolormesh(xs, ys, dm, cmap="viridis", shading="auto")
        for r in land_rings:
            ax.plot(r[:, 0], r[:, 1], color="0.55", lw=0.4)
        for r in target_rings:
            ax.plot(r[:, 0], r[:, 1], color="black", lw=1.0)
        x, y, lon, lat, d = pt
        ax.plot(x, y, "r*", ms=18, zorder=5)
        ax.add_patch(Circle((x, y), d, fill=False, color="red", lw=1.6, zorder=4))
        ax.annotate(f"({lon:.2f}°E, {lat:.2f}°N)\n{circle_label} {d:.0f} km",
                    (x, y), textcoords="offset points", xytext=(12, 12),
                    fontsize=11, color="red", weight="bold",
                    bbox=dict(fc="white", ec="red", alpha=0.85))
        ax.set_title(title, fontsize=14)
        ax.set_aspect("equal")
        ax.set_xlim(region_km[0], region_km[2])
        ax.set_ylim(region_km[1], region_km[3])
        ax.set_xlabel("km")
        ax.set_ylabel("km")

    draw(axes[0], dist_sea, results["sea"],
         f"{cfg['cn']}：离海最远点（距海 {results['sea'][4]:.0f} km）", "距海")
    if cfg["border"]:
        draw(axes[1], dist_b, results["border"],
             f"对比：离任意国界最远（整国最大内切圆，{results['border'][4]:.0f} km）", "距界")

    out = f"farthest_{country.lower()}.png"
    fig.tight_layout()
    fig.savefig(out, dpi=150, bbox_inches="tight")
    print(f"[{country}] 图已保存: {out}，总耗时 {time.time()-t0:.0f}s", flush=True)

if __name__ == "__main__":
    # EDT 自检
    f = np.array([0.0, BIG, BIG, BIG, 0.0])
    d = edt1d(f)
    assert np.allclose(d, [0, 1, 4, 1, 0]), d
    main(sys.argv[1] if len(sys.argv) > 1 else "France")
