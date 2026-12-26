//! Exports only. The contract is `include/dockly_native.h`.
#![deny(unsafe_op_in_unsafe_fn)]

mod add_item;
mod add_item_ffi;
mod attribute;
mod attribute_ffi;
mod bridge;
mod devices;
mod devices_ffi;
mod dock;
mod dock_ffi;
mod ffi;
mod filter;
mod filter_ffi;
mod flow;
mod flow_exec;
mod flow_startup;
mod guard;
mod guard_exec;
mod guard_ffi;
mod item;
mod item_ffi;
mod memory;
mod memory_ffi;
mod naming;
mod naming_ffi;
mod scan;
mod scan_ffi;
mod scan_text;
mod search;
mod search_ffi;
mod sites;
mod sites_ffi;
mod sysinfo;
mod sysinfo_ffi;
mod watch;
mod watch_ffi;

pub use devices::Device;
pub use memory::MemoryInfo;
pub use sysinfo::SystemInfo;
pub use watch::WatchCounts;

/// Must equal `DN_ABI_VERSION` in the header.
const ABI_VERSION: u32 = 11;

#[no_mangle]
pub extern "C" fn dn_abi_version() -> u32 {
    ABI_VERSION
}
