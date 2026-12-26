//! Export of the process memory reader. Same contract as the rest of `lib.rs`.

use crate::{ffi, memory, MemoryInfo};

/// # Safety
/// `out` is null, or points to a writable object of at least `out->struct_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn dn_memory_info_read(out: *mut MemoryInfo) -> i32 {
    // SAFETY: as above.
    ffi::guard(|| unsafe { ffi::write_out(out, memory::read) })
}
