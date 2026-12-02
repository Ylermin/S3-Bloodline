//! S3 diagnostic bridge, opaque copy variant. No graphics PSO or RTV changes.
//! The host must provide a native back buffer in COPY_DEST.
use std::sync::{Mutex, Once, OnceLock};
use std::sync::atomic::{AtomicBool, Ordering};
use windows::Win32::Graphics::Direct3D12::*;
use windows::Win32::Graphics::Dxgi::Common::{DXGI_FORMAT, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM};
use windows::Win32::System::LibraryLoader::{GetModuleHandleW, GetProcAddress};
use windows::core::{w, s};
use super::{Host, HostList};

type FrameFn = unsafe extern "C" fn(u32, u32, u32, *mut u8, u32, *mut u32) -> i32;

fn callback() -> Option<FrameFn> {
    // The existing native mod loader owns the module. Never load a new DLL here.
    let module = unsafe { GetModuleHandleW(w!("gta6-mod-sdk.dll")) }.ok()?;
    let proc = unsafe { GetProcAddress(module, s!("s3_sandbar_frame_v1")) }?;
    Some(unsafe { std::mem::transmute::<_, FrameFn>(proc) })
}

pub(super) fn draw(host: &Host, list: &HostList, back: &ID3D12Resource,
                   format: DXGI_FORMAT, (width, height): (u32, u32), active: bool) {
    static ENABLED: OnceLock<bool> = OnceLock::new();
    static REFUSED: AtomicBool = AtomicBool::new(false);
    static PROXY: Once = Once::new();
    static MISSING: Once = Once::new();
    static FOUND: Once = Once::new();
    static RECORDED: Once = Once::new();
    static CPU_ONLY: OnceLock<bool> = OnceLock::new();
    static CPU_LOG: Once = Once::new();
    static FORMAT_LOG: Once = Once::new();
    static SCRATCH: Mutex<Vec<u8>> = Mutex::new(Vec::new());
    if !*ENABLED.get_or_init(|| std::env::var_os("S3_SANDBAR_NATIVE").is_some_and(|v| v == "1"))
        || REFUSED.load(Ordering::Acquire) { return; }
    if crate::streamline::swap_chain_proxied() || crate::streamline::fsr::live_swap_chain() {
        PROXY.call_once(|| tracing::warn!("S3 native: proxy swap chain; refusing overlay"));
        return;
    }
    if !(320..=4096).contains(&width) || !(200..=2160).contains(&height) {
        return;
    }
    let Some(frame) = callback() else {
        MISSING.call_once(|| tracing::warn!("S3 native: callback not found; no overlay"));
        return;
    };
    FOUND.call_once(|| tracing::info!("S3 native: SDK callback found"));
    let Ok(mut pixels) = SCRATCH.try_lock() else { return; };
    let cap = width as usize * height as usize * 4;
    if pixels.len() < cap {
        let extra = cap - pixels.len();
        if pixels.try_reserve_exact(extra).is_err() { return; }
        pixels.resize(cap, 0);
    }
    let mut rect = [0u32; 4];
    // ABI: the SDK may write at most cap bytes and four u32s to rect.
    let status = unsafe { frame(width, height, u32::from(active), pixels.as_mut_ptr(), cap as u32, rect.as_mut_ptr()) };
    if status != 1 || !active { return; }
    let [x, y, w, h] = rect;
    if w == 0 || h == 0 || x >= width || y >= height || w > width - x || h > height - y { return; }
    let row_bytes = w as usize * 4;
    let used = row_bytes * h as usize;
    if used > cap { return; }
    if *CPU_ONLY.get_or_init(|| std::env::var_os("S3_NATIVE_CPU_ONLY").is_some_and(|v| v == "1")) {
        CPU_LOG.call_once(|| tracing::info!(w, h, "S3 native: CPU-only bitmap received; no GPU commands"));
        return;
    }
    // Support only exact 8-bit formats until the copy path is validated.
    let bgra = match format {
        DXGI_FORMAT_R8G8B8A8_UNORM => false,
        DXGI_FORMAT_B8G8R8A8_UNORM => true,
        _ => {
            FORMAT_LOG.call_once(|| tracing::warn!(format = format.0, "S3 native: copy format unsupported"));
            return;
        }
    };
    let desc = unsafe { back.GetDesc() };
    if desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Format != format
        || desc.SampleDesc.Count != 1 || desc.DepthOrArraySize != 1
        || desc.MipLevels != 1 || desc.Width != width as u64 || desc.Height != height {
        FORMAT_LOG.call_once(|| tracing::warn!(format = format.0, "S3 native: back buffer description mismatch; no copy"));
        return;
    }
    // D3D12 buffer-to-texture rows require a 256-byte pitch and a 512-byte
    // aligned footprint offset. Offset zero satisfies the latter requirement.
    let pitch = (row_bytes + 255) & !255;
    let bytes = pitch * h as usize;
    let Some((picture, data)) = host.upload_buffer_own(bytes as u64) else {
        REFUSED.store(true, Ordering::Release);
        tracing::warn!("S3 native: copy upload failed; disabled for this run");
        return;
    };
    if data.is_null() {
        REFUSED.store(true, Ordering::Release);
        return;
    }
    // Fresh upload allocation: never rewrite memory still in flight. Fill
    // padding too. Transparent pixels become dark opaque pixels in this mode.
    unsafe {
        std::ptr::write_bytes(data, 0, bytes);
        for (row, src) in pixels[..used].chunks_exact(row_bytes).enumerate() {
            let dst = std::slice::from_raw_parts_mut(data.add(row * pitch), row_bytes);
            for (input, output) in src.chunks_exact(4).zip(dst.chunks_exact_mut(4)) {
                let (r, g, b) = if input[3] == 0 { (16, 12, 16) } else { (input[0], input[1], input[2]) };
                if bgra {
                    output.copy_from_slice(&[b, g, r, 255]);
                } else {
                    output.copy_from_slice(&[r, g, b, 255]);
                }
            }
        }
    }
    // Keep source alive until host-list retirement. Upload heaps are in
    // GENERIC_READ, which includes COPY_SOURCE. The destination is already
    // COPY_DEST at the caller; no barriers or graphics pipeline needed here.
    list.keep(&picture);
    #[cfg(feature = "diagnostics")]
    let _ours = crate::replay::record::unrecorded();
    unsafe {
        let source = D3D12_TEXTURE_COPY_LOCATION {
            pResource: std::mem::transmute_copy(&picture),
            Type: D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
            Anonymous: D3D12_TEXTURE_COPY_LOCATION_0 {
                PlacedFootprint: D3D12_PLACED_SUBRESOURCE_FOOTPRINT {
                    Offset: 0,
                    Footprint: D3D12_SUBRESOURCE_FOOTPRINT {
                        Format: format, Width: w, Height: h, Depth: 1, RowPitch: pitch as u32,
                    },
                },
            },
        };
        let destination = D3D12_TEXTURE_COPY_LOCATION {
            pResource: std::mem::transmute_copy(back),
            Type: D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
            Anonymous: D3D12_TEXTURE_COPY_LOCATION_0 { SubresourceIndex: 0 },
        };
        list.list.CopyTextureRegion(&destination, x, y, 0, &source, None);
    }
    RECORDED.call_once(|| tracing::info!(w, h, pitch, format = format.0, "S3 native: first opaque copy recorded; GPU completion not confirmed"));
}
