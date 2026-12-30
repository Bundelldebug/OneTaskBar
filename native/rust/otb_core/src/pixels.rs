use core::slice;

// ============================================================================
// 1. MediaFlight 2x2 BGRA Mipmap Downsampler
// ============================================================================

#[no_mangle]
pub unsafe extern "C" fn otb_mipmap_downsample_bgra(
    src: *const u8,
    sw: i32,
    sh: i32,
    dst: *mut u8,
    dw: i32,
    dh: i32,
) {
    if src.is_null() || dst.is_null() || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 {
        return;
    }
    let swu = sw as usize;
    let shu = sh as usize;
    let dwu = dw as usize;
    let dhu = dh as usize;
    let src_s = slice::from_raw_parts(src, swu * shu * 4);
    let dst_s = slice::from_raw_parts_mut(dst, dwu * dhu * 4);
    let row_bytes = swu * 4;
    let max_x = swu - 1;
    let max_y = shu - 1;

    for y in 0..dhu {
        let sy0 = (y * 2).min(max_y);
        let sy1 = (y * 2 + 1).min(max_y);
        let row_a = &src_s[sy0 * row_bytes..(sy0 + 1) * row_bytes];
        let row_b = &src_s[sy1 * row_bytes..(sy1 + 1) * row_bytes];
        let out_row = &mut dst_s[y * dwu * 4..(y + 1) * dwu * 4];

        // Fast interior loop (no bounds clamps needed when x*2+1 < sw)
        let fast_w = if swu >= 2 { dwu.min(swu / 2) } else { 0 };
        for x in 0..fast_w {
            let l = x * 8;
            let r = l + 4;
            let o = x * 4;
            out_row[o] = ((row_a[l] as u16 + row_a[r] as u16 + row_b[l] as u16 + row_b[r] as u16 + 2) >> 2) as u8;
            out_row[o + 1] = ((row_a[l + 1] as u16 + row_a[r + 1] as u16 + row_b[l + 1] as u16 + row_b[r + 1] as u16 + 2) >> 2) as u8;
            out_row[o + 2] = ((row_a[l + 2] as u16 + row_a[r + 2] as u16 + row_b[l + 2] as u16 + row_b[r + 2] as u16 + 2) >> 2) as u8;
            out_row[o + 3] = ((row_a[l + 3] as u16 + row_a[r + 3] as u16 + row_b[l + 3] as u16 + row_b[r + 3] as u16 + 2) >> 2) as u8;
        }
        for x in fast_w..dwu {
            let sx0 = (x * 2).min(max_x) * 4;
            let sx1 = (x * 2 + 1).min(max_x) * 4;
            let o = x * 4;
            for c in 0..4 {
                out_row[o + c] = ((row_a[sx0 + c] as u16
                    + row_a[sx1 + c] as u16
                    + row_b[sx0 + c] as u16
                    + row_b[sx1 + c] as u16
                    + 2)
                    >> 2) as u8;
            }
        }
    }
}

// ============================================================================
// 2. Refraction 4-Pass Separable Box Blur + SDF Bevel Renderer
// ============================================================================

const K_REFRACTION: f64 = 17.0;
const K_EDGE: f64 = 26.0;
const K_OUTER_WIDTH: f64 = 7.0;
const K_OUTER_REFRACTION: f64 = 12.0;
const K_RIM_STRENGTH: f64 = 0.4;
const K_VIBRANCE: f64 = 1.35;
const K_LIGHT_X: f64 = -0.45;
const K_LIGHT_Y: f64 = -0.89;

#[inline]
fn clamp_f64(v: f64, lo: f64, hi: f64) -> f64 {
    if v < lo {
        lo
    } else if v > hi {
        hi
    } else {
        v
    }
}

#[inline]
fn smooth(a: f64, b: f64, x: f64) -> f64 {
    let t = clamp_f64((x - a) / (b - a), 0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

#[inline]
fn bevel(depth: f64, width: f64) -> f64 {
    if width <= 0.0 {
        return 0.0;
    }
    let v = 1.0 - clamp_f64(depth / width, 0.0, 1.0);
    let inside = 1.0 - v * v;
    1.0 - if inside > 0.0 { inside.sqrt() } else { 0.0 }
}

#[inline]
fn sdf_round_rect(x: f64, y: f64, hw: f64, hh: f64, r: f64) -> (f64, f64, f64) {
    let qx = x.abs() - (hw - r);
    let qy = y.abs() - (hh - r);
    let ox = if qx > 0.0 { qx } else { 0.0 };
    let oy = if qy > 0.0 { qy } else { 0.0 };
    let outer = (ox * ox + oy * oy).sqrt();
    let sx = if x < 0.0 { -1.0 } else { 1.0 };
    let sy = if y < 0.0 { -1.0 } else { 1.0 };
    let (nx, ny) = if outer > 1e-6 {
        (sx * ox / outer, sy * oy / outer)
    } else if qx > qy {
        (sx, 0.0)
    } else {
        (0.0, sy)
    };
    let m = if qx > qy { qx } else { qy };
    let d = outer + if m < 0.0 { m } else { 0.0 } - r;
    (d, nx, ny)
}

// Fast horizontal box blur with fixed-point reciprocal (matches exact integer division for 0..255*span)
fn box_blur_h(src: &[u32], dst: &mut [u32], w: usize, h: usize, radius: usize) {
    let span = (radius * 2 + 1) as u32;
    let recip = (((1u64 << 24) + span as u64 - 1) / span as u64) as u32;
    let max_x = w - 1;
    for y in 0..h {
        let row_in = &src[y * w..(y + 1) * w];
        let row_out = &mut dst[y * w..(y + 1) * w];
        let mut r: u32 = 0;
        let mut g: u32 = 0;
        let mut b: u32 = 0;
        let p0 = row_in[0];
        let left_cnt = (radius + 1) as u32;
        r += ((p0 >> 16) & 255) * left_cnt;
        g += ((p0 >> 8) & 255) * left_cnt;
        b += (p0 & 255) * left_cnt;
        for k in 1..=radius {
            let p = row_in[k.min(max_x)];
            r += (p >> 16) & 255;
            g += (p >> 8) & 255;
            b += p & 255;
        }
        let mut i = 0;
        while i < w {
            let rr = (r.wrapping_mul(recip)) >> 24;
            let gg = (g.wrapping_mul(recip)) >> 24;
            let bb = (b.wrapping_mul(recip)) >> 24;
            row_out[i] = (rr << 16) | (gg << 8) | bb;
            let add_p = row_in[(i + radius + 1).min(max_x)];
            let drop_p = row_in[i.saturating_sub(radius)];
            r = r + ((add_p >> 16) & 255) - ((drop_p >> 16) & 255);
            g = g + ((add_p >> 8) & 255) - ((drop_p >> 8) & 255);
            b = b + (add_p & 255) - (drop_p & 255);
            i += 1;
        }
    }
}

// Cache-friendly vertical box blur: iterates row-by-row maintaining running sums across all x!
fn box_blur_v(src: &[u32], dst: &mut [u32], w: usize, h: usize, radius: usize) {
    let span = (radius * 2 + 1) as u32;
    let recip = (((1u64 << 24) + span as u64 - 1) / span as u64) as u32;
    let max_y = h - 1;
    let mut sr = vec![0u32; w];
    let mut sg = vec![0u32; w];
    let mut sb = vec![0u32; w];

    let top_cnt = (radius + 1) as u32;
    let r0 = &src[0..w];
    for x in 0..w {
        let p = r0[x];
        sr[x] = ((p >> 16) & 255) * top_cnt;
        sg[x] = ((p >> 8) & 255) * top_cnt;
        sb[x] = (p & 255) * top_cnt;
    }
    for k in 1..=radius {
        let rk = &src[k.min(max_y) * w..(k.min(max_y) + 1) * w];
        for x in 0..w {
            let p = rk[x];
            sr[x] += (p >> 16) & 255;
            sg[x] += (p >> 8) & 255;
            sb[x] += p & 255;
        }
    }

    for y in 0..h {
        let out_row = &mut dst[y * w..(y + 1) * w];
        let add_row = &src[(y + radius + 1).min(max_y) * w..((y + radius + 1).min(max_y) + 1) * w];
        let drop_row = &src[y.saturating_sub(radius) * w..(y.saturating_sub(radius) + 1) * w];
        for x in 0..w {
            let rr = (sr[x].wrapping_mul(recip)) >> 24;
            let gg = (sg[x].wrapping_mul(recip)) >> 24;
            let bb = (sb[x].wrapping_mul(recip)) >> 24;
            out_row[x] = (rr << 16) | (gg << 8) | bb;
            let add_p = add_row[x];
            let drop_p = drop_row[x];
            sr[x] = sr[x] + ((add_p >> 16) & 255) - ((drop_p >> 16) & 255);
            sg[x] = sg[x] + ((add_p >> 8) & 255) - ((drop_p >> 8) & 255);
            sb[x] = sb[x] + (add_p & 255) - (drop_p & 255);
        }
    }
}

/// Two rounds of the box blur over the whole picture.
fn soften(src: &[u32], w: usize, h: usize, radius: usize) -> Vec<u32> {
    let mut b1 = vec![0u32; w * h];
    let mut b2 = vec![0u32; w * h];
    box_blur_h(src, &mut b1, w, h, radius);
    box_blur_v(&b1, &mut b2, w, h, radius);
    box_blur_h(&b2, &mut b1, w, h, radius);
    box_blur_v(&b1, &mut b2, w, h, radius);
    b2
}

/// The same outside `hole` (left, top, right, bottom), which is left empty: four strips around it, each blurred with
/// the pixels that reach into it (two rounds of `radius`), so what is kept is the same to the bit.
fn soften_around(src: &[u32], w: usize, h: usize, radius: usize, hole: (usize, usize, usize, usize)) -> Vec<u32> {
    let (left, top, right, bottom) = hole;
    let reach = radius * 2;
    if left + reach * 2 >= right || top + reach * 2 >= bottom || right > w || bottom > h {
        return soften(src, w, h, radius);
    }
    let mut out = vec![0u32; w * h];
    for (x0, y0, x1, y1) in [(0, 0, w, top), (0, bottom, w, h), (0, top, left, bottom), (right, top, w, bottom)] {
        if x0 >= x1 || y0 >= y1 {
            continue;
        }
        let (fx, fy) = (x0.saturating_sub(reach), y0.saturating_sub(reach));
        let (tx, ty) = ((x1 + reach).min(w), (y1 + reach).min(h));
        let wide = tx - fx;
        let mut strip = Vec::with_capacity(wide * (ty - fy));
        for y in fy..ty {
            strip.extend_from_slice(&src[y * w + fx..y * w + tx]);
        }
        let soft = soften(&strip, wide, ty - fy, radius);
        for y in y0..y1 {
            let from = (y - fy) * wide + (x0 - fx);
            out[y * w + x0..y * w + x1].copy_from_slice(&soft[from..from + x1 - x0]);
        }
    }
    out
}

#[no_mangle]
pub unsafe extern "C" fn otb_refraction_render(
    screen: *const u32,
    aw: i32,
    ah: i32,
    off_x: i32,
    off_y: i32,
    w: i32,
    h: i32,
    radius: f32,
    scale: f32,
    dark: i32,
    rim: i32,
    soft_radius: i32,
    out_pbgra: *mut u8,
) {
    if screen.is_null() || out_pbgra.is_null() || aw <= 0 || ah <= 0 || w <= 0 || h <= 0 {
        return;
    }
    let awu = aw as usize;
    let ahu = ah as usize;
    let wu = w as usize;
    let hu = h as usize;
    let soft = soft_radius.max(1) as usize;
    let src = slice::from_raw_parts(screen, awu * ahu);
    // A rim leaves the middle of the panel out, and its pixels look outwards from where they are: only the blur of the
    // band is read. The pixel beside is read too, and one more is rounding.
    let band = (K_EDGE * scale as f64).ceil() as i32 + 2;
    let hole = (off_x + band, off_y + band, off_x + w - band, off_y + h - band);
    let b2 = if rim != 0 && hole.0 >= 0 && hole.1 >= 0 && hole.2 > hole.0 && hole.3 > hole.1 {
        soften_around(src, awu, ahu, soft, (hole.0 as usize, hole.1 as usize, hole.2 as usize, hole.3 as usize))
    } else {
        soften(src, awu, ahu, soft)
    };
    let out = slice::from_raw_parts_mut(out_pbgra, wu * hu * 4);
    bend(&b2, aw, ah, off_x, off_y, w, h, radius, scale, dark, rim, out);
}

/// The softened screen seen through the glass of a panel.
#[allow(clippy::too_many_arguments)]
fn bend(b2: &[u32], aw: i32, ah: i32, off_x: i32, off_y: i32, w: i32, h: i32, radius: f32, scale: f32, dark: i32, rim: i32, out: &mut [u8]) {
    let (awu, ahu, wu) = (aw as usize, ah as usize, w as usize);
    out.fill(0);

    let s = scale as f64;
    let half_w = w as f64 * 0.5;
    let half_h = h as f64 * 0.5;
    let bend_edge = K_REFRACTION * s;
    let edge = K_EDGE * s;
    let outer_w = K_OUTER_WIDTH * s;
    let outer_r = K_OUTER_REFRACTION * s;
    let corner = (radius as f64).min(half_w.min(half_h));
    let is_dark = dark != 0;
    let is_rim = rim != 0;
    let (tint_r, tint_g, tint_b) = if is_dark { (28.0, 28.0, 30.0) } else { (250.0, 250.0, 252.0) };
    let tint_a = if is_rim { if is_dark { 0.62 } else { 0.5 } } else { 0.5 };
    let edge_dark = if is_dark { 0.32 * 0.4 } else { 0.32 };
    let max_ax = (aw - 1) as f64;
    let max_ay = (ah - 1) as f64;
    let off_xf = off_x as f64;
    let off_yf = off_y as f64;
    let skip_x_end = ((w as f64 - edge).ceil() as i32 - 1).max(0);
    let edge_i = edge as i32;
    let skip_y_lo = edge_i;
    let skip_y_hi = (h as f64 - edge) as i32;

    for y in 0..h {
        let py = y as f64 + 0.5 - half_h;
        let row_out = &mut out[(y as usize) * wu * 4..((y as usize) + 1) * wu * 4];
        let in_y_mid = is_rim && (y as f64) > edge && (y as f64) < (h as f64 - edge);
        let _ = (skip_y_lo, skip_y_hi);
        let mut x = 0i32;
        while x < w {
            if in_y_mid && (x as f64) > edge && (x as f64) < (w as f64 - edge) {
                x = skip_x_end + 1;
                continue;
            }
            let px = x as f64 + 0.5 - half_w;
            let (d, nx, ny) = sdf_round_rect(px, py, half_w, half_h, corner);
            let mut coverage = clamp_f64(0.5 - d, 0.0, 1.0);
            if coverage <= 0.0 {
                x += 1;
                continue;
            }
            let depth = if -d > 0.0 { -d } else { 0.0 };
            let fade = if is_rim {
                1.0 - smooth(edge * 0.12, edge * 0.62, depth)
            } else {
                1.0
            };
            if fade <= 0.0 {
                x += 1;
                continue;
            }
            coverage *= fade;
            let lip = 1.0 - smooth(0.0, outer_w, depth);
            let bend = bend_edge * bevel(depth, edge) + outer_r * bevel(depth, outer_w) * lip;
            let sx = off_xf + x as f64 + 0.5 + nx * bend;
            let sy = off_yf + y as f64 + 0.5 + ny * bend;
            let fx = clamp_f64(sx - 0.5, 0.0, max_ax);
            let fy = clamp_f64(sy - 0.5, 0.0, max_ay);
            let x0 = fx as usize;
            let y0 = fy as usize;
            let x1 = (x0 + 1).min(awu - 1);
            let y1 = (y0 + 1).min(ahu - 1);
            let tx = fx - x0 as f64;
            let ty = fy - y0 as f64;
            let w00 = (1.0 - tx) * (1.0 - ty);
            let w01 = tx * (1.0 - ty);
            let w10 = (1.0 - tx) * ty;
            let w11 = tx * ty;
            let p00 = b2[y0 * awu + x0];
            let p01 = b2[y0 * awu + x1];
            let p10 = b2[y1 * awu + x0];
            let p11 = b2[y1 * awu + x1];

            let mut r = ((p00 >> 16) & 255) as f64 * w00
                + ((p01 >> 16) & 255) as f64 * w01
                + ((p10 >> 16) & 255) as f64 * w10
                + ((p11 >> 16) & 255) as f64 * w11;
            let mut g = ((p00 >> 8) & 255) as f64 * w00
                + ((p01 >> 8) & 255) as f64 * w01
                + ((p10 >> 8) & 255) as f64 * w10
                + ((p11 >> 8) & 255) as f64 * w11;
            let mut b = (p00 & 255) as f64 * w00
                + (p01 & 255) as f64 * w01
                + (p10 & 255) as f64 * w10
                + (p11 & 255) as f64 * w11;

            let luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            r = luma + (r - luma) * K_VIBRANCE;
            g = luma + (g - luma) * K_VIBRANCE;
            b = luma + (b - luma) * K_VIBRANCE;
            r += (tint_r - r) * tint_a;
            g += (tint_g - g) * tint_a;
            b += (tint_b - b) * tint_a;

            let shine = (nx * K_LIGHT_X + ny * K_LIGHT_Y).max(0.0);
            let line = 1.0 - smooth(0.0, 1.4 * s, depth);
            let mask = 1.0 - smooth(0.0, 2.2 * s, depth);
            let darken = 1.0 - edge_dark * line * (1.0 - shine);
            let glow = K_RIM_STRENGTH * mask * (0.25 + 0.75 * shine) * 255.0;

            let o = (x as usize) * 4;
            row_out[o] = (clamp_f64(b * darken + glow, 0.0, 255.0) * coverage) as u8;
            row_out[o + 1] = (clamp_f64(g * darken + glow, 0.0, 255.0) * coverage) as u8;
            row_out[o + 2] = (clamp_f64(r * darken + glow, 0.0, 255.0) * coverage) as u8;
            row_out[o + 3] = (coverage * 255.0).round() as u8;
            x += 1;
        }
    }
}

// ============================================================================
// 3. TrayPixels Flood-Fill Background Removal & FNV-1a Hash
// ============================================================================

#[inline]
fn spread(a: u32, b: u32) -> i32 {
    let db = ((a & 255) as i32 - (b & 255) as i32).abs();
    let dg = (((a >> 8) & 255) as i32 - ((b >> 8) & 255) as i32).abs();
    let dr = (((a >> 16) & 255) as i32 - ((b >> 16) & 255) as i32).abs();
    db.max(dg).max(dr)
}

#[no_mangle]
pub unsafe extern "C" fn otb_tray_hash(
    frame: *const u32,
    fw: i32,
    fh: i32,
    left: i32,
    top: i32,
    side: i32,
) -> u64 {
    if frame.is_null() || side < 8 || left < 0 || top < 0 || left + side > fw || top + side > fh {
        return 0;
    }
    let fwu = fw as usize;
    let lu = left as usize;
    let tu = top as usize;
    let su = side as usize;
    let pixels = slice::from_raw_parts(frame, fwu * (fh as usize));
    let mut hash: u64 = 14695981039346656037;
    for y in 0..su {
        let row = &pixels[(tu + y) * fwu + lu..(tu + y) * fwu + lu + su];
        for &p in row {
            hash ^= (p & 0x00FF_FFFF) as u64;
            hash = hash.wrapping_mul(1099511628211);
        }
    }
    if hash == 0 { 1 } else { hash }
}

#[no_mangle]
pub unsafe extern "C" fn otb_tray_remove_background(pixels: *mut u32, side: i32) {
    if pixels.is_null() || side <= 0 {
        return;
    }
    let su = side as usize;
    let total = su * su;
    let pix = slice::from_raw_parts_mut(pixels, total);
    let back = pix[0];
    let source = pix.to_vec();
    for p in pix.iter_mut() {
        *p |= 0xFF00_0000;
    }

    let mut seen = vec![0u8; total];
    let mut cleared = vec![0u8; total];
    let mut queue = Vec::with_capacity(total);
    for i in 0..su {
        queue.push(i);
        queue.push((su - 1) * su + i);
        queue.push(i * su);
        queue.push(i * su + su - 1);
    }
    let mut head = 0usize;
    while head < queue.len() {
        let idx = queue[head];
        head += 1;
        if seen[idx] != 0 {
            continue;
        }
        seen[idx] = 1;
        if spread(source[idx], back) > 6 {
            continue;
        }
        pix[idx] = 0;
        cleared[idx] = 1;
        let x = idx % su;
        let y = idx / su;
        if x > 0 && seen[idx - 1] == 0 {
            queue.push(idx - 1);
        }
        if x + 1 < su && seen[idx + 1] == 0 {
            queue.push(idx + 1);
        }
        if y > 0 && seen[idx - su] == 0 {
            queue.push(idx - su);
        }
        if y + 1 < su && seen[idx + su] == 0 {
            queue.push(idx + su);
        }
    }

    let mut distances = Vec::with_capacity(total);
    for i in 0..total {
        if cleared[i] == 0 {
            let d = spread(source[i], back);
            if d > 40 {
                distances.push(d);
            }
        }
    }
    if distances.len() < 4 {
        return;
    }
    let q75 = distances.len() * 3 / 4;
    let (_, nth, _) = distances.select_nth_unstable(q75);
    let reference = (*nth).max(48) as f64;

    // 2-pixel BFS depth map from cleared pixels
    let mut depth = vec![0u8; total];
    queue.clear();
    for i in 0..total {
        if cleared[i] != 0 {
            queue.push(i);
        }
    }
    head = 0;
    while head < queue.len() {
        let idx = queue[head];
        head += 1;
        let reached = if cleared[idx] != 0 { 0 } else { depth[idx] };
        if reached >= 2 {
            continue;
        }
        let x = idx % su;
        let y = idx / su;
        let next = reached + 1;
        if x > 0 && cleared[idx - 1] == 0 && depth[idx - 1] == 0 {
            depth[idx - 1] = next;
            queue.push(idx - 1);
        }
        if x + 1 < su && cleared[idx + 1] == 0 && depth[idx + 1] == 0 {
            depth[idx + 1] = next;
            queue.push(idx + 1);
        }
        if y > 0 && cleared[idx - su] == 0 && depth[idx - su] == 0 {
            depth[idx - su] = next;
            queue.push(idx - su);
        }
        if y + 1 < su && cleared[idx + su] == 0 && depth[idx + su] == 0 {
            depth[idx + su] = next;
            queue.push(idx + su);
        }
    }

    let br = ((back >> 16) & 255) as f64;
    let bg = ((back >> 8) & 255) as f64;
    let bb = (back & 255) as f64;
    for i in 0..total {
        if depth[i] == 0 || cleared[i] != 0 {
            continue;
        }
        let alpha = (spread(source[i], back) as f64 / reference).min(1.0);
        if alpha >= 0.97 {
            continue;
        }
        if alpha < 0.05 {
            pix[i] = 0;
            continue;
        }
        let a_byte = (alpha * 255.0 + 0.5) as u32;
        let inv = 1.0 - alpha;
        let sb = clamp_f64(((source[i] & 255) as f64 - bb * inv) / alpha, 0.0, 255.0) as u32;
        let sg = clamp_f64((((source[i] >> 8) & 255) as f64 - bg * inv) / alpha, 0.0, 255.0) as u32;
        let sr = clamp_f64((((source[i] >> 16) & 255) as f64 - br * inv) / alpha, 0.0, 255.0) as u32;
        pix[i] = (a_byte << 24) | (sr << 16) | (sg << 8) | sb;
    }
}

// ============================================================================
// 4. IconShape 64x64 Squircle & Edge Analyzer (Zero Heap Allocations)
// ============================================================================

#[repr(C)]
pub struct OtbIconAnalysis {
    pub squircle: i32,
    pub full_artwork: i32,
    pub has_edge: i32,
    pub edge_r: f32,
    pub edge_g: f32,
    pub edge_b: f32,
    pub has_box: i32,
    pub box_left: f32,
    pub box_top: f32,
    pub box_right: f32,
    pub box_bottom: f32,
    pub bg_dark: i32,
}

#[inline]
fn alpha64(data: &[u8], x: i32, y: i32) -> i32 {
    data[((y * 64 + x) * 4 + 3) as usize] as i32
}

#[no_mangle]
pub unsafe extern "C" fn otb_icon_analyze_64(bgra64: *const u8, out: *mut OtbIconAnalysis) {
    if bgra64.is_null() || out.is_null() {
        return;
    }
    let data = slice::from_raw_parts(bgra64, 64 * 64 * 4);
    let mut left = 64i32;
    let mut top = 64i32;
    let mut right = -1i32;
    let mut bottom = -1i32;
    let mut solid_ge = 0i32;
    let mut visible = 0i32;
    let mut contrasting = 0i32;
    let mut opaque = 0i32;
    let mut edge_count = 0i32;
    let mut best = 0usize;
    let mut count = [0i32; 512];
    let mut red = [0i32; 512];
    let mut green = [0i32; 512];
    let mut blue = [0i32; 512];

    for y in 0..64i32 {
        for x in 0..64i32 {
            let off = ((y * 64 + x) * 4) as usize;
            let a = data[off + 3] as i32;
            if a >= 112 {
                solid_ge += 1;
                visible += 1;
                if x < left { left = x; }
                if x > right { right = x; }
                if y < top { top = y; }
                if y > bottom { bottom = y; }
                let light = (data[off + 2] as f64 * 0.213
                    + data[off + 1] as f64 * 0.715
                    + data[off] as f64 * 0.072)
                    / 255.0;
                if light < 0.8 {
                    contrasting += 1;
                }
            }
            if a >= 224 {
                opaque += 1;
                let boundary = x < 2
                    || y < 2
                    || x > 61
                    || y > 61
                    || alpha64(data, x - 2, y) < 224
                    || alpha64(data, x + 2, y) < 224
                    || alpha64(data, x, y - 2) < 224
                    || alpha64(data, x, y + 2) < 224;
                if boundary {
                    let bkt = ((data[off + 2] as usize) >> 5) * 64
                        + ((data[off + 1] as usize) >> 5) * 8
                        + ((data[off] as usize) >> 5);
                    count[bkt] += 1;
                    red[bkt] += data[off + 2] as i32;
                    green[bkt] += data[off + 1] as i32;
                    blue[bkt] += data[off] as i32;
                    edge_count += 1;
                    if count[bkt] > count[best] {
                        best = bkt;
                    }
                }
            }
        }
    }

    let w = right - left + 1;
    let h = bottom - top + 1;
    let square_ok = w >= 16 && h >= 16 && (w - h).abs() as f64 <= (w.max(h) as f64) * 0.12;
    let has_box = square_ok && (solid_ge as f64) / ((w * h) as f64) >= 0.86;

    let mut is_squircle = false;
    if square_ok {
        let mut solid_gt = 0i32;
        for y in top..=bottom {
            for x in left..=right {
                if alpha64(data, x, y) > 112 {
                    solid_gt += 1;
                }
            }
        }
        if (solid_gt as f64) / ((w * h) as f64) >= 0.855 {
            let mut corners = 0;
            for &cx in &[left + 1, right - 1] {
                for &cy in &[top + 1, bottom - 1] {
                    if alpha64(data, cx, cy) > 112 {
                        corners += 1;
                    }
                }
            }
            if corners <= 1 {
                let probe_y = top + (((h - 1) as f64 * 0.125).round() as i32).max(1);
                let mut edge_x = left;
                while edge_x <= right && alpha64(data, edge_x, probe_y) < 112 {
                    edge_x += 1;
                }
                let edge_inset = (edge_x - left) as f64 / (w as f64);
                if (0.045..=0.135).contains(&edge_inset) {
                    let inset = ((w as f64 * 0.13).round() as i32).max(1);
                    let mut sides_ok = true;
                    for &sy in &[top + (h as f64 * 0.12) as i32, bottom - (h as f64 * 0.12) as i32] {
                        if alpha64(data, left + inset, sy) < 112 || alpha64(data, right - inset, sy) < 112 {
                            sides_ok = false;
                        }
                    }
                    for &sx in &[left + (w as f64 * 0.12) as i32, right - (w as f64 * 0.12) as i32] {
                        if alpha64(data, sx, top + inset) < 112 || alpha64(data, sx, bottom - inset) < 112 {
                            sides_ok = false;
                        }
                    }
                    if sides_ok {
                        let mut total_depth = 0.0f64;
                        let half = w.min(h) / 2;
                        for &dx in &[1i32, -1i32] {
                            for &dy in &[1i32, -1i32] {
                                let sx = if dx > 0 { left } else { left + w - 1 };
                                let sy = if dy > 0 { top } else { top + h - 1 };
                                for k in 0..half {
                                    let a = alpha64(data, sx + dx * k, sy + dy * k);
                                    total_depth += 1.0 - a as f64 / 255.0;
                                    if a >= 250 {
                                        break;
                                    }
                                }
                            }
                        }
                        if total_depth / 4.0 / (w as f64) >= 0.097 {
                            is_squircle = true;
                        }
                    }
                }
            }
        }
    }

    let has_edge = ((opaque as f64) > 4096.0 * 0.68 || has_box)
        && edge_count > 0
        && (count[best] as f64) > (edge_count as f64) * 0.35;
    let bg_dark = visible > 0 && (contrasting as f64) < (visible as f64) * 0.06;

    *out = OtbIconAnalysis {
        squircle: if is_squircle { 1 } else { 0 },
        full_artwork: if (opaque as f64) > 4096.0 * 0.96 { 1 } else { 0 },
        has_edge: if has_edge { 1 } else { 0 },
        edge_r: if has_edge { (red[best] / count[best]) as f32 / 255.0 } else { 0.0 },
        edge_g: if has_edge { (green[best] / count[best]) as f32 / 255.0 } else { 0.0 },
        edge_b: if has_edge { (blue[best] / count[best]) as f32 / 255.0 } else { 0.0 },
        has_box: if has_box { 1 } else { 0 },
        box_left: if has_box { left as f32 } else { 0.0 },
        box_top: if has_box { top as f32 } else { 0.0 },
        box_right: if has_box { (left + w) as f32 } else { 0.0 },
        box_bottom: if has_box { (top + h) as f32 } else { 0.0 },
        bg_dark: if bg_dark { 1 } else { 0 },
    };
}

// ============================================================================
// 5. ArtworkPalette 512-Bin Dominant Color & WCAG Contrast Solver
// ============================================================================

#[repr(C)]
pub struct OtbRgb {
    pub r: i32,
    pub g: i32,
    pub b: i32,
}

#[inline]
fn srgb_chan(c: i32) -> f64 {
    let x = c as f64 / 255.0;
    if x <= 0.04045 {
        x / 12.92
    } else {
        ((x + 0.055) / 1.055).powf(2.4)
    }
}

#[inline]
fn luminance(c: (i32, i32, i32)) -> f64 {
    0.2126 * srgb_chan(c.0) + 0.7152 * srgb_chan(c.1) + 0.0722 * srgb_chan(c.2)
}

#[inline]
fn contrast(a: (i32, i32, i32), b: (i32, i32, i32)) -> f64 {
    let x = luminance(a);
    let y = luminance(b);
    (x.max(y) + 0.05) / (x.min(y) + 0.05)
}

#[inline]
fn shade(c: (i32, i32, i32), factor: f64) -> (i32, i32, i32) {
    (
        (c.0 as f64 * factor).round() as i32,
        (c.1 as f64 * factor).round() as i32,
        (c.2 as f64 * factor).round() as i32,
    )
}

#[inline]
fn on_white(c: (i32, i32, i32), opacity: i32) -> (i32, i32, i32) {
    let a = opacity as f64 / 255.0 * 0.955;
    (
        (c.0 as f64 * a + 255.0 * (1.0 - a)).round() as i32,
        (c.1 as f64 * a + 255.0 * (1.0 - a)).round() as i32,
        (c.2 as f64 * a + 255.0 * (1.0 - a)).round() as i32,
    )
}

#[no_mangle]
pub unsafe extern "C" fn otb_palette_extract(
    bgra: *const u8,
    pixel_count: usize,
    out_dominant: *mut OtbRgb,
    out_tone: *mut OtbRgb,
    out_progress: *mut OtbRgb,
) -> i32 {
    if bgra.is_null() || pixel_count == 0 || out_dominant.is_null() || out_tone.is_null() || out_progress.is_null() {
        return 0;
    }
    let data = slice::from_raw_parts(bgra, pixel_count * 4);
    let mut weights = [0i64; 512];
    let mut red = [0i64; 512];
    let mut green = [0i64; 512];
    let mut blue = [0i64; 512];
    let mut total = 0i32;
    let mut colorful = 0i32;

    for chunk in data.chunks_exact(4) {
        if chunk[3] < 128 {
            continue;
        }
        let b = chunk[0] as i32;
        let g = chunk[1] as i32;
        let r = chunk[2] as i32;
        let high = r.max(g).max(b);
        let low = r.min(g).min(b);
        let is_color = high - low >= 28 && high > 50 && low < 225;
        let weight = if is_color { (2 + (high - low) / 64) as i64 } else { 1i64 };
        let key = ((r >> 5) * 64 + (g >> 5) * 8 + (b >> 5)) as usize;
        weights[key] += weight;
        red[key] += r as i64 * weight;
        green[key] += g as i64 * weight;
        blue[key] += b as i64 * weight;
        total += 1;
        if is_color {
            colorful += 1;
        }
    }

    if total == 0 {
        return 0;
    }
    let prefer_color = (colorful as f64) >= (total as f64) * 0.12;
    let mut best: isize = -1;
    for i in 0..512 {
        if weights[i] == 0 {
            continue;
        }
        let r = (red[i] / weights[i]) as i32;
        let g = (green[i] / weights[i]) as i32;
        let b = (blue[i] / weights[i]) as i32;
        if prefer_color && r.max(g).max(b) - r.min(g).min(b) < 28 {
            continue;
        }
        if best < 0 || weights[i] > weights[best as usize] {
            best = i as isize;
        }
    }
    if best < 0 {
        return 0;
    }
    let bi = best as usize;
    let dom = (
        (red[bi] / weights[bi]) as i32,
        (green[bi] / weights[bi]) as i32,
        (blue[bi] / weights[bi]) as i32,
    );
    let text = (244, 248, 245);
    let mut tone = shade(dom, 0.45);
    for _ in 0..32 {
        if contrast(text, on_white(tone, 220)) >= 5.4 {
            break;
        }
        tone = shade(tone, 0.90);
    }
    let low = dom.0.min(dom.1).min(dom.2);
    let high = dom.0.max(dom.1).max(dom.2);
    let prog = if high - low < 24 {
        (99, 83, 255)
    } else {
        let stretch = |v: i32| 32 + 223 * (v - low) / (high - low);
        (stretch(dom.0), stretch(dom.1), stretch(dom.2))
    };

    *out_dominant = OtbRgb { r: dom.0, g: dom.1, b: dom.2 };
    *out_tone = OtbRgb { r: tone.0, g: tone.1, b: tone.2 };
    *out_progress = OtbRgb { r: prog.0, g: prog.1, b: prog.2 };
    1
}

// ============================================================================
// 6. Adaptive Ink Mean Luminance (BGRA DIB Section, replaces 64x GDI GetPixel)
// ============================================================================

#[no_mangle]
pub unsafe extern "C" fn otb_mean_luminance_bgra(bgra: *const u8, pixel_count: usize) -> f64 {
    if bgra.is_null() || pixel_count == 0 {
        return -1.0;
    }
    let data = slice::from_raw_parts(bgra, pixel_count * 4);
    let mut sum_r = 0u64;
    let mut sum_g = 0u64;
    let mut sum_b = 0u64;
    for chunk in data.chunks_exact(4) {
        sum_b += chunk[0] as u64;
        sum_g += chunk[1] as u64;
        sum_r += chunk[2] as u64;
    }
    (0.2126 * sum_r as f64 + 0.7152 * sum_g as f64 + 0.0722 * sum_b as f64)
        / (255.0 * pixel_count as f64)
}

// ============================================================================
// 7. Fast Inward Edge-Scan Icon Padding Trimmer (Bit-Exact Bounds)
// ============================================================================

#[inline]
fn row_has_opaque(row: &[u8]) -> bool {
    let mut i = 3usize;
    let n = row.len();
    // 4-pixel unrolled alpha check
    while i + 12 < n {
        if row[i] > 24 || row[i + 4] > 24 || row[i + 8] > 24 || row[i + 12] > 24 {
            return true;
        }
        i += 16;
    }
    while i < n {
        if row[i] > 24 {
            return true;
        }
        i += 4;
    }
    false
}

#[no_mangle]
pub unsafe extern "C" fn otb_icon_trim_bounds(
    bgra: *const u8,
    w: i32,
    h: i32,
    out_left: *mut i32,
    out_top: *mut i32,
    out_right: *mut i32,
    out_bottom: *mut i32,
) -> i32 {
    if bgra.is_null()
        || w < 2
        || h < 2
        || out_left.is_null()
        || out_top.is_null()
        || out_right.is_null()
        || out_bottom.is_null()
    {
        return 0;
    }
    let wu = w as usize;
    let hu = h as usize;
    let stride = wu * 4;
    let data = slice::from_raw_parts(bgra, hu * stride);

    // 1. Scan top edge downward
    let mut top = hu;
    for y in 0..hu {
        if row_has_opaque(&data[y * stride..(y + 1) * stride]) {
            top = y;
            break;
        }
    }
    if top == hu {
        return 0;
    }

    // 2. Scan bottom edge upward
    let mut bottom = top;
    for y in (top..hu).rev() {
        if row_has_opaque(&data[y * stride..(y + 1) * stride]) {
            bottom = y;
            break;
        }
    }

    // 3. Narrow left & right bounds across [top..=bottom] only scanning outside current bounds
    let mut left = wu;
    let mut right = 0usize;
    for y in top..=bottom {
        let row = &data[y * stride..(y + 1) * stride];
        if left > 0 {
            let mut x = 0usize;
            while x < left {
                if *row.get_unchecked(x * 4 + 3) > 24 {
                    left = x;
                    break;
                }
                x += 1;
            }
        }
        if right + 1 < wu {
            let mut x = wu - 1;
            while x > right {
                if *row.get_unchecked(x * 4 + 3) > 24 {
                    right = x;
                    break;
                }
                if x == 0 {
                    break;
                }
                x -= 1;
            }
        }
        if left == 0 && right + 1 == wu {
            break;
        }
    }

    let l = left as i32;
    let t = top as i32;
    let r = right as i32;
    let b = bottom as i32;
    if r < l {
        return 0;
    }
    let span = (r - l + 1).max(b - t + 1) as f64;
    let pad = ((span * 0.025).ceil() as i32).max(1);
    let fl = (l - pad).max(0);
    let ft = (t - pad).max(0);
    let fr = (r + pad).min(w - 1);
    let fb = (b + pad).min(h - 1);
    if fl == 0 && ft == 0 && fr == w - 1 && fb == h - 1 {
        return 0;
    }
    *out_left = fl;
    *out_top = ft;
    *out_right = fr;
    *out_bottom = fb;
    1
}

// ============================================================================
// 8. Fluid Auto-Glow 36-Bucket Hue & Vividness Extractor (Zero fmod libcalls)
// ============================================================================

#[inline(always)]
fn fluid_hue_fast(r: f32, g: f32, b: f32, max: f32, inv_delta: f32) -> f32 {
    if max == r {
        let h = (g - b) * inv_delta;
        if h < 0.0 { h + 6.0 } else { h }
    } else if max == g {
        (b - r) * inv_delta + 2.0
    } else {
        (r - g) * inv_delta + 4.0
    }
}

#[inline]
fn fluid_hue_f64(r: f64, g: f64, b: f64, max: f64, delta: f64) -> f64 {
    if max == r {
        let h = (g - b) / delta;
        if h < 0.0 { h + 6.0 } else { h }
    } else if max == g {
        (b - r) / delta + 2.0
    } else {
        (r - g) / delta + 4.0
    }
}

#[inline]
fn fluid_pack(r: f64, g: f64, b: f64) -> u32 {
    (((r * 255.0).round() as u32) << 16)
        | (((g * 255.0).round() as u32) << 8)
        | ((b * 255.0).round() as u32)
}

#[no_mangle]
pub unsafe extern "C" fn otb_fluid_glow_extract(bgra: *const u8, pixel_count: usize) -> u32 {
    const K_FALLBACK: u32 = 0xFF8A3D;
    const K_SILVER: u32 = 0xE4EAF4;
    const K_BUCKETS: usize = 36;
    if bgra.is_null() || pixel_count == 0 {
        return K_FALLBACK;
    }
    let data = slice::from_raw_parts(bgra, pixel_count * 4);
    let mut weight = [0.0f64; K_BUCKETS];
    let mut red = [0.0f64; K_BUCKETS];
    let mut green = [0.0f64; K_BUCKETS];
    let mut blue = [0.0f64; K_BUCKETS];
    let mut counted = 0i32;

    // Integer pre-filtering skips dark/desaturated pixels without any float conversion!
    // max < 0.12 => max_u8 <= 30; delta < 0.06 => delta_u8 <= 15; delta / max < 0.1 => delta_u8 * 10 < max_u8.
    const INV255: f32 = 1.0 / 255.0;
    for chunk in data.chunks_exact(4) {
        if chunk[3] < 128 {
            continue;
        }
        counted += 1;
        let bi = chunk[0] as i32;
        let gi = chunk[1] as i32;
        let ri = chunk[2] as i32;
        let max_i = ri.max(gi).max(bi);
        if max_i <= 30 {
            continue;
        }
        let min_i = ri.min(gi).min(bi);
        let delta_i = max_i - min_i;
        if delta_i <= 15 || delta_i * 10 < max_i {
            continue;
        }
        let r = ri as f32 * INV255;
        let g = gi as f32 * INV255;
        let b = bi as f32 * INV255;
        let max_f = max_i as f32 * INV255;
        let delta_f = delta_i as f32 * INV255;
        let inv_delta = 1.0 / delta_f;
        let hue6 = fluid_hue_fast(r, g, b, max_f, inv_delta);
        let bucket = ((hue6 * 6.0) as usize).min(K_BUCKETS - 1);
        let amount = ((delta_f / max_f) * max_f.sqrt()) as f64;
        weight[bucket] += amount;
        red[bucket] += r as f64 * amount;
        green[bucket] += g as f64 * amount;
        blue[bucket] += b as f64 * amount;
    }
    if counted == 0 {
        return K_FALLBACK;
    }
    let mut best = 0usize;
    let mut most = -1.0f64;
    for n in 0..K_BUCKETS {
        let sum = weight[n] + weight[(n + 1) % K_BUCKETS] + weight[(n + K_BUCKETS - 1) % K_BUCKETS];
        if sum > most {
            most = sum;
            best = n;
        }
    }
    if most < counted as f64 * 0.015 {
        return K_SILVER;
    }
    let mut r = 0.0f64;
    let mut g = 0.0f64;
    let mut b = 0.0f64;
    let mut total = 0.0f64;
    for d in [-1isize, 0, 1] {
        let n = ((best as isize + d + K_BUCKETS as isize) as usize) % K_BUCKETS;
        r += red[n];
        g += green[n];
        b += blue[n];
        total += weight[n];
    }
    if total <= 0.0 {
        return K_SILVER;
    }
    let ar = r / total;
    let ag = g / total;
    let ab = b / total;
    let max = ar.max(ag).max(ab);
    let min = ar.min(ag).min(ab);
    let delta = max - min;
    if delta < 0.08 {
        return K_SILVER;
    }
    let hue = fluid_hue_f64(ar, ag, ab, max, delta) * 60.0;
    let saturation = clamp_f64(delta / max, 0.55, 1.0);
    let value = max.max(0.92);
    let c = value * saturation;
    let x = c * (1.0 - (((hue / 60.0) % 2.0) - 1.0).abs());
    let m = value - c;
    let (rr, gg, bb) = if hue < 60.0 {
        (c, x, 0.0)
    } else if hue < 120.0 {
        (x, c, 0.0)
    } else if hue < 180.0 {
        (0.0, c, x)
    } else if hue < 240.0 {
        (0.0, x, c)
    } else if hue < 300.0 {
        (x, 0.0, c)
    } else {
        (c, 0.0, x)
    };
    fluid_pack(rr + m, gg + m, bb + m)
}

/// Fills a 32-bit BGRA canvas with a solid opaque color (B, G, R, 255).
#[no_mangle]
pub unsafe extern "C" fn otb_wallpaper_fill_bgra(
    dst: *mut u8,
    pixel_count: usize,
    b: u8,
    g: u8,
    r: u8,
) {
    if dst.is_null() || pixel_count == 0 {
        return;
    }
    let packed = u32::from_le_bytes([b, g, r, 255]);
    if (dst as usize) % 4 == 0 {
        let words = core::slice::from_raw_parts_mut(dst as *mut u32, pixel_count);
        words.fill(packed);
    } else {
        let bytes = core::slice::from_raw_parts_mut(dst, pixel_count * 4);
        for px in bytes.chunks_exact_mut(4) {
            px[0] = b;
            px[1] = g;
            px[2] = r;
            px[3] = 255;
        }
    }
}

/// Premultiplied BGRA alpha-over composite onto an opaque wallpaper canvas.
/// Bit-exact with `dst[c] = src[c] + dst[c] * (255 - a) / 255`, `dst[3] = 255`.
#[no_mangle]
pub unsafe extern "C" fn otb_wallpaper_composite_pbgra(
    dst: *mut u8,
    dst_w: usize,
    to_x: usize,
    to_y: usize,
    src: *const u8,
    copy_w: usize,
    copy_h: usize,
) {
    if dst.is_null() || src.is_null() || copy_w == 0 || copy_h == 0 {
        return;
    }
    let row_bytes = copy_w * 4;
    for y in 0..copy_h {
        let dst_row = core::slice::from_raw_parts_mut(
            dst.add(((to_y + y) * dst_w + to_x) * 4),
            row_bytes,
        );
        let src_row = core::slice::from_raw_parts(src.add(y * row_bytes), row_bytes);
        let mut x = 0usize;
        while x < row_bytes {
            let a = *src_row.get_unchecked(x + 3) as u32;
            if a == 255 {
                *dst_row.get_unchecked_mut(x) = *src_row.get_unchecked(x);
                *dst_row.get_unchecked_mut(x + 1) = *src_row.get_unchecked(x + 1);
                *dst_row.get_unchecked_mut(x + 2) = *src_row.get_unchecked(x + 2);
                *dst_row.get_unchecked_mut(x + 3) = 255;
            } else if a != 0 {
                let inv = 255 - a;
                let b0 = *dst_row.get_unchecked(x) as u32;
                let g0 = *dst_row.get_unchecked(x + 1) as u32;
                let r0 = *dst_row.get_unchecked(x + 2) as u32;
                *dst_row.get_unchecked_mut(x) =
                    (*src_row.get_unchecked(x) as u32 + (b0 * inv) / 255) as u8;
                *dst_row.get_unchecked_mut(x + 1) =
                    (*src_row.get_unchecked(x + 1) as u32 + (g0 * inv) / 255) as u8;
                *dst_row.get_unchecked_mut(x + 2) =
                    (*src_row.get_unchecked(x + 2) as u32 + (r0 * inv) / 255) as u8;
                *dst_row.get_unchecked_mut(x + 3) = 255;
            } else {
                *dst_row.get_unchecked_mut(x + 3) = 255;
            }
            x += 4;
        }
    }
}

/// Computes the strided average RGB color of a BGRA wallpaper canvas.
#[no_mangle]
pub unsafe extern "C" fn otb_wallpaper_average_rgb(
    bgra: *const u8,
    pixel_count: usize,
    stride_pixels: usize,
    out_r: *mut u8,
    out_g: *mut u8,
    out_b: *mut u8,
) -> i32 {
    if bgra.is_null() || pixel_count == 0 || stride_pixels == 0 || out_r.is_null() || out_g.is_null() || out_b.is_null() {
        return 0;
    }
    let data = core::slice::from_raw_parts(bgra, pixel_count * 4);
    let step = stride_pixels * 4;
    let mut r: u64 = 0;
    let mut g: u64 = 0;
    let mut b: u64 = 0;
    let mut n: u64 = 0;
    let mut i = 0usize;
    while i < data.len() {
        b += *data.get_unchecked(i) as u64;
        g += *data.get_unchecked(i + 1) as u64;
        r += *data.get_unchecked(i + 2) as u64;
        n += 1;
        i += step;
    }
    if n == 0 {
        return 0;
    }
    *out_r = (r / n) as u8;
    *out_g = (g / n) as u8;
    *out_b = (b / n) as u8;
    1
}

#[cfg(test)]
mod refraction_tests {
    use super::*;

    #[test]
    fn a_rim_blurs_only_its_band_and_looks_the_same() {
        let mut seed = 0x1234_5678u32;
        for (w, h, scale, corner) in [(420, 640, 1.0f32, 34.0f32), (700, 180, 1.25, 28.0), (380, 900, 2.0, 60.0), (61, 300, 1.0, 20.0), (57, 58, 1.0, 5.0), (300, 300, 1.5, 150.0)] {
            // The screen may end beside the panel: nothing, or less than the margin, is around it.
            for (left, top, right, bottom) in [(31, 31, 31, 31), (0, 0, 31, 31), (62, 5, 0, 62)] {
                let (aw, ah) = (w + left + right, h + top + bottom);
                let screen: Vec<u32> = (0..aw * ah).map(|_| { seed = seed.wrapping_mul(1664525).wrapping_add(1013904223); seed >> 8 }).collect();
                let soft = (2.0 * scale).round().max(1.0) as usize;
                let mut expected = vec![0u8; (w * h * 4) as usize];
                let mut got = expected.clone();
                bend(&soften(&screen, aw as usize, ah as usize, soft), aw, ah, left, top, w, h, corner, scale, 1, 1, &mut expected);
                unsafe { otb_refraction_render(screen.as_ptr(), aw, ah, left, top, w, h, corner, scale, 1, 1, soft as i32, got.as_mut_ptr()) };
                assert!(expected.iter().any(|&v| v != 0));
                assert!(expected == got, "{w}x{h} at {scale}, {left} {top} {right} {bottom}");
            }
        }
    }

    #[test]
    #[ignore = "timing"]
    fn rim_time() {
        let (w, h) = (700, 900);
        let (aw, ah) = (w + 62, h + 62);
        let screen: Vec<u32> = (0..(aw * ah) as u32).map(|i| i.wrapping_mul(2654435761) >> 8).collect();
        let mut out = vec![0u8; (w * h * 4) as usize];
        for _ in 0..3 {
            let t = std::time::Instant::now();
            for _ in 0..20 { std::hint::black_box(soften(&screen, aw as usize, ah as usize, 2)); }
            let whole = t.elapsed() / 20;
            let t = std::time::Instant::now();
            for _ in 0..20 { unsafe { otb_refraction_render(screen.as_ptr(), aw, ah, 31, 31, w, h, 34.0, 1.0, 1, 1, 2, out.as_mut_ptr()) }; }
            println!("whole blur alone {whole:?}, rim with its blur {:?}", t.elapsed() / 20);
        }
    }
}
