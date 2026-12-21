//! The Windows calls behind the device inventory: volume APIs and the Configuration Manager.

use std::ffi::c_void;

use super::*;
use crate::ffi::{ERR_ARG, ERR_OS};

const CR_SUCCESS: u32 = 0;
const CR_BUFFER_SMALL: u32 = 0x1A;
const FILTER_ENUMERATOR: u32 = 0x1;
const FILTER_PRESENT: u32 = 0x100;
const FILTER_CLASS: u32 = 0x200;
const DN_STARTED: u32 = 0x8;
const DN_HAS_PROBLEM: u32 = 0x400;
const PROPERTY_DESCRIPTION: u32 = 0x01;
const PROPERTY_MANUFACTURER: u32 = 0x0C;
const PROPERTY_FRIENDLY_NAME: u32 = 0x0D;

const DRIVE_REMOVABLE: u32 = 2;
const DRIVE_REMOTE: u32 = 4;
const DRIVE_CDROM: u32 = 5;
const SEM_FAILCRITICALERRORS: u32 = 1;

#[link(name = "cfgmgr32")]
extern "system" {
    fn CM_Get_Device_ID_List_SizeW(length: *mut u32, filter: *const u16, flags: u32) -> u32;
    fn CM_Get_Device_ID_ListW(filter: *const u16, buffer: *mut u16, length: u32, flags: u32) -> u32;
    fn CM_Locate_DevNodeW(node: *mut u32, id: *const u16, flags: u32) -> u32;
    fn CM_Get_DevNode_Status(status: *mut u32, problem: *mut u32, node: u32, flags: u32) -> u32;
    fn CM_Get_DevNode_Registry_PropertyW(
        node: u32,
        property: u32,
        kind: *mut u32,
        buffer: *mut u16,
        bytes: *mut u32,
        flags: u32,
    ) -> u32;
}

#[link(name = "kernel32")]
extern "system" {
    fn GetLogicalDrives() -> u32;
    fn GetDriveTypeW(root: *const u16) -> u32;
    fn GetVolumeInformationW(
        root: *const u16,
        name: *mut u16,
        name_length: u32,
        serial: *mut u32,
        component_length: *mut u32,
        flags: *mut u32,
        file_system: *mut u16,
        file_system_length: u32,
    ) -> i32;
    fn GetDiskFreeSpaceExW(root: *const u16, available: *mut u64, total: *mut u64, free: *mut u64) -> i32;
    fn SetThreadErrorMode(mode: u32, old: *mut u32) -> i32;
}

#[link(name = "dxgi")]
extern "system" {
    fn CreateDXGIFactory1(riid: *const Guid, factory: *mut *mut c_void) -> i32;
}

/// `GUID` in memory order.
#[repr(C)]
struct Guid {
    data1: u32,
    data2: u16,
    data3: u16,
    data4: [u8; 8],
}

/// IID_IDXGIFactory1 {770aae78-f26f-4dba-a829-253c83d1b387}.
const IID_FACTORY1: Guid =
    Guid { data1: 0x770a_ae78, data2: 0xf26f, data3: 0x4dba, data4: [0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87] };
const DXGI_ERROR_NOT_FOUND: i32 = 0x887A_0002_u32 as i32;
const DXGI_ADAPTER_FLAG_SOFTWARE: u32 = 2;

/// `DXGI_ADAPTER_DESC1`, x64 layout. Only the fields read below are used.
#[repr(C)]
struct AdapterDesc1 {
    description: [u16; 128],
    vendor_id: u32,
    device_id: u32,
    sub_sys_id: u32,
    revision: u32,
    dedicated_video_memory: usize,
    dedicated_system_memory: usize,
    shared_system_memory: usize,
    luid: [u32; 2],
    flags: u32,
}
const _: () = assert!(std::mem::size_of::<AdapterDesc1>() == 312);

/// Calls a COM method by its vtable slot. Every slot used here takes `this` as its first argument.
///
/// # Safety
/// `object` must be a live COM interface pointer whose vtable has the method at `slot`, and `F`
/// must match that method's signature.
unsafe fn com<F: Copy>(object: *mut c_void, slot: usize) -> F {
    // SAFETY: a COM object starts with its vtable pointer, and the caller guarantees `slot` exists.
    unsafe {
        let vtable = *(object as *const *const *const c_void);
        std::mem::transmute_copy::<*const c_void, F>(&*vtable.add(slot))
    }
}

/// (vendor id, device id, dedicated video memory) of each hardware adapter. Software adapters
/// (the basic render driver) are left out. An empty list when DXGI is unavailable.
fn dxgi_adapters() -> Vec<(u16, u16, u64)> {
    type Factory = *mut c_void;
    type Enum = unsafe extern "system" fn(*mut c_void, u32, *mut *mut c_void) -> i32;
    type Desc = unsafe extern "system" fn(*mut c_void, *mut AdapterDesc1) -> i32;
    type Release = unsafe extern "system" fn(*mut c_void) -> u32;

    let mut adapters = Vec::new();
    let mut factory: Factory = std::ptr::null_mut();
    // SAFETY: the IID is a constant and the out-pointer is writable.
    if unsafe { CreateDXGIFactory1(&IID_FACTORY1, &mut factory) } < 0 || factory.is_null() {
        return adapters;
    }
    for index in 0.. {
        let mut adapter: *mut c_void = std::ptr::null_mut();
        // SAFETY: slot 12 is IDXGIFactory1::EnumAdapters1, a live factory, a writable out-pointer.
        let status = unsafe { com::<Enum>(factory, 12)(factory, index, &mut adapter) };
        if status == DXGI_ERROR_NOT_FOUND || status < 0 || adapter.is_null() {
            break; // past the last adapter, or an error: keep what was read
        }
        let mut desc = std::mem::MaybeUninit::<AdapterDesc1>::zeroed();
        // SAFETY: slot 10 is IDXGIAdapter1::GetDesc1, which writes one AdapterDesc1.
        let ok = unsafe { com::<Desc>(adapter, 10)(adapter, desc.as_mut_ptr()) } >= 0;
        if ok {
            // SAFETY: GetDesc1 succeeded, so the struct is fully written.
            let desc = unsafe { desc.assume_init() };
            if desc.flags & DXGI_ADAPTER_FLAG_SOFTWARE == 0 {
                adapters.push((desc.vendor_id as u16, desc.device_id as u16, desc.dedicated_video_memory as u64));
            }
        }
        // SAFETY: slot 2 is IUnknown::Release; the adapter reference returned above is released once.
        unsafe { com::<Release>(adapter, 2)(adapter) };
    }
    // SAFETY: slot 2 is IUnknown::Release; the factory reference is released once.
    unsafe { com::<Release>(factory, 2)(factory) };
    adapters
}

fn wide(text: &str) -> Vec<u16> {
    text.encode_utf16().chain([0]).collect()
}

pub fn list(kind: u32) -> Result<Vec<Device>, i32> {
    match kind {
        STORAGE => volumes(),
        USB => present(kind, "USB", FILTER_ENUMERATOR),
        HID => present(kind, "HID", FILTER_ENUMERATOR),
        SERIAL => present(kind, "{4d36e978-e325-11ce-bfc1-08002be10318}", FILTER_CLASS),
        BLUETOOTH => present(kind, "{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}", FILTER_CLASS),
        NETWORK => present(kind, "{4d36e972-e325-11ce-bfc1-08002be10318}", FILTER_CLASS),
        DISPLAY => present(kind, "{4d36e968-e325-11ce-bfc1-08002be10318}", FILTER_CLASS),
        SENSOR => present(kind, "{5175d334-c371-4806-b3ba-71fd53c9258d}", FILTER_CLASS),
        _ => Err(ERR_ARG),
    }
}

/// Local, removable, optical and mapped drives. Sizes of remote drives are not queried, because an
/// unreachable server would block the call.
fn volumes() -> Result<Vec<Device>, i32> {
    // SAFETY: no arguments.
    let mask = unsafe { GetLogicalDrives() };
    if mask == 0 {
        return Err(ERR_OS);
    }
    let mut old_mode = 0;
    // SAFETY: a writable u32. Stops "insert a disk" dialogs for empty drives, on this thread only.
    unsafe { SetThreadErrorMode(SEM_FAILCRITICALERRORS, &mut old_mode) };
    let found = (0..26u8).filter(|bit| mask & (1 << bit) != 0).map(|bit| volume(char::from(b'A' + bit))).collect();
    // SAFETY: restores the value read above; the second pointer may be null.
    unsafe { SetThreadErrorMode(old_mode, std::ptr::null_mut()) };
    Ok(found)
}

fn volume(letter: char) -> Device {
    let path = format!("{letter}:\\");
    let root = wide(&path);
    let mut device = Device::new(STORAGE);
    put(&mut device.id, &path);
    put(&mut device.name, &path);
    // SAFETY: a NUL-terminated string.
    let drive_type = unsafe { GetDriveTypeW(root.as_ptr()) };
    match drive_type {
        DRIVE_REMOVABLE | DRIVE_CDROM => device.flags |= REMOVABLE,
        DRIVE_REMOTE => {
            device.flags |= REMOTE;
            return device;
        }
        _ => {}
    }
    let (mut label, mut file_system) = ([0u16; 261], [0u16; 261]);
    let none = std::ptr::null_mut();
    // SAFETY: both buffers are writable for the lengths given; unused out-pointers may be null.
    let ready = unsafe {
        GetVolumeInformationW(root.as_ptr(), label.as_mut_ptr(), 261, none, none, none, file_system.as_mut_ptr(), 261)
    } != 0;
    if !ready {
        return device; // no media, or not readable
    }
    device.flags |= STARTED;
    let label = from_wide(&label);
    if !label.is_empty() {
        device.name = [0; NAME_LEN];
        put(&mut device.name, &label);
    }
    put(&mut device.detail, &from_wide(&file_system));
    let (mut total, mut free) = (0, 0);
    // SAFETY: writable u64s; the first out-pointer may be null.
    if unsafe { GetDiskFreeSpaceExW(root.as_ptr(), std::ptr::null_mut(), &mut total, &mut free) } != 0 {
        device.flags |= HAS_SIZE;
        device.total_bytes = total;
        device.free_bytes = free;
    }
    device
}

/// Instance ids of the present devices that match the filter.
fn id_list(filter: &[u16], flags: u32) -> Result<Vec<u16>, i32> {
    // retried because a device can arrive between the two calls
    for _ in 0..4 {
        let mut length = 0;
        // SAFETY: a writable u32 and a NUL-terminated filter.
        if unsafe { CM_Get_Device_ID_List_SizeW(&mut length, filter.as_ptr(), flags) } != CR_SUCCESS {
            return Err(ERR_OS);
        }
        let mut buffer = vec![0u16; length.max(1) as usize];
        // SAFETY: the buffer holds the number of characters passed.
        match unsafe { CM_Get_Device_ID_ListW(filter.as_ptr(), buffer.as_mut_ptr(), buffer.len() as u32, flags) } {
            CR_SUCCESS => return Ok(buffer),
            CR_BUFFER_SMALL => continue,
            _ => return Err(ERR_OS),
        }
    }
    Err(ERR_OS)
}

fn property(node: u32, which: u32) -> String {
    let mut buffer = [0u16; 512];
    let mut bytes = size_of_val(&buffer) as u32;
    // SAFETY: the buffer is writable for `bytes` bytes; the type pointer may be null.
    let status = unsafe {
        CM_Get_DevNode_Registry_PropertyW(node, which, std::ptr::null_mut(), buffer.as_mut_ptr(), &mut bytes, 0)
    };
    if status == CR_SUCCESS {
        from_wide(&buffer)
    } else {
        String::new() // the property is optional
    }
}

fn present(kind: u32, filter: &str, how: u32) -> Result<Vec<Device>, i32> {
    let ids = id_list(&wide(filter), how | FILTER_PRESENT)?;
    // display adapters are matched to DXGI by PCI vendor and device id; empty when DXGI is missing
    let mut adapters = if kind == DISPLAY { dxgi_adapters() } else { Vec::new() };
    let mut found = Vec::new();
    for id in split_wide_list(&ids) {
        let terminated: Vec<u16> = id.iter().copied().chain([0]).collect();
        let mut node = 0;
        // SAFETY: a writable u32 and a NUL-terminated id.
        if unsafe { CM_Locate_DevNodeW(&mut node, terminated.as_ptr(), 0) } != CR_SUCCESS {
            continue; // unplugged since the list was made
        }
        let mut name = property(node, PROPERTY_FRIENDLY_NAME);
        if name.is_empty() {
            name = property(node, PROPERTY_DESCRIPTION);
        }
        // the Ports class also holds parallel ports
        if kind == SERIAL && !name.contains("(COM") {
            continue;
        }
        let text = from_wide(id);
        let mut device = Device::new(kind);
        // display ids are PCI\VEN_xxxx&DEV_xxxx, not USB\VID_ and PID_
        let (vendor, product) = if kind == DISPLAY { ("VEN_", "DEV_") } else { ("VID_", "PID_") };
        device.vendor_id = hex_after(&text, vendor);
        device.product_id = hex_after(&text, product);
        let (mut status, mut problem) = (0, 0);
        // SAFETY: two writable u32s.
        if unsafe { CM_Get_DevNode_Status(&mut status, &mut problem, node, 0) } == CR_SUCCESS {
            if status & DN_STARTED != 0 {
                device.flags |= STARTED;
            }
            if status & DN_HAS_PROBLEM != 0 {
                device.flags |= PROBLEM;
                device.problem = problem;
            }
        }
        if kind == DISPLAY {
            if let Some(at) = adapters.iter().position(|a| a.0 == device.vendor_id && a.1 == device.product_id) {
                let (_, _, memory) = adapters.remove(at);
                device.flags |= VIDEO_MEMORY;
                device.total_bytes = memory;
            }
        }
        put(&mut device.id, &text);
        put(&mut device.name, &name);
        put(&mut device.detail, &property(node, PROPERTY_MANUFACTURER));
        found.push(device);
    }
    Ok(found)
}
