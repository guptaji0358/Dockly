//! Process attribution: which card owns each process and what role it has (was the decision part of
//! `ProcInspect::attribute` in scripts/src/procinspect_attr.cpp). Pure logic, no Windows calls and no
//! strings: C++ compares paths and names (with Qt) into the flags below and writes the sentences.

use std::collections::HashMap;
use std::slice;

use crate::ffi;

/// `AttrProc::flags`.
pub const PROC_HAS_WINDOW: u32 = 1;
/// This process is `\system32\services.exe` (its children are services).
pub const PROC_IS_SCM: u32 = 2;
/// The folder of its executable is shared by many programs.
pub const PROC_SHARED_DIR: u32 = 4;

/// Card flags.
pub const CARD_PACKAGED: u8 = 1;

/// Signal bits per (process, card) pair.
pub const SIG_EXACT: u8 = 1;
pub const SIG_PACKAGE: u8 = 2;
pub const SIG_UNDER_DIR: u8 = 4;
pub const SIG_PUBLISHER: u8 = 8;

/// `ProcInspect::Class` values.
const MAIN: u32 = 0;
const ESSENTIAL: u32 = 1;
const CANDIDATE: u32 = 2;
const UNKNOWN: u32 = 3;

/// Why a process got its class.
pub const WHY_UNOWNED: u32 = 0;
pub const WHY_MAIN: u32 = 1;
pub const WHY_ESSENTIAL: u32 = 2;
pub const WHY_CANDIDATE: u32 = 3;
pub const WHY_WINDOW: u32 = 4;
pub const WHY_SERVICE: u32 = 5;
pub const WHY_MAIN_CHILD: u32 = 6;
pub const WHY_SHARED_DIR: u32 = 7;
pub const WHY_WINDOW_BELOW: u32 = 8;
pub const WHY_NO_ANCHOR: u32 = 9;

const MAX_DEPTH: usize = 32;

/// Mirrors `dn_attr_proc` in the header.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct AttrProc {
    pub pid: u32,
    pub ppid: u32,
    /// FILETIME ticks; 0 when unreadable.
    pub created: u64,
    /// `PROC_*`.
    pub flags: u32,
    pub reserved: u32,
}

/// Mirrors `dn_attr_verdict` in the header.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct AttrVerdict {
    /// Index of the valid parent, else -1.
    pub parent: i32,
    /// Card index, else -1.
    pub owner: i32,
    pub class: u32,
    /// `WHY_*`.
    pub why: u32,
    /// For `WHY_MAIN_CHILD`: index of the live Main ancestor, else -1.
    pub anchor: i32,
    /// Nonzero when the parent relationship completed the attribution.
    pub via_parent: u32,
}

struct Signal {
    score: u32,
    strong: bool,
}

fn signal(bits: u8) -> Signal {
    let exact = bits & SIG_EXACT != 0;
    let package = bits & SIG_PACKAGE != 0;
    let mut score = 3 * (u32::from(exact) + u32::from(package));
    let strong = exact || package;
    if !strong && bits & SIG_UNDER_DIR != 0 {
        score += 2 + u32::from(bits & SIG_PUBLISHER != 0);
    }
    Signal { score, strong }
}

/// The valid ancestors of `from`, nearest first, bounded so a cycle cannot loop for ever.
fn ancestors(parent: &[Option<usize>], from: usize) -> impl Iterator<Item = usize> + '_ {
    std::iter::successors(parent[from], move |&a| parent[a]).take(MAX_DEPTH)
}

/// `signals` and `tied` hold `procs.len() * cards.len()` bytes, row per process. `tied` is set to 1
/// for the cards that tie for a process; it must arrive zeroed.
pub fn attribute(procs: &[AttrProc], cards: &[u8], signals: &[u8], tied: &mut [u8]) -> Vec<AttrVerdict> {
    let n = procs.len();
    let m = cards.len();
    let by_pid: HashMap<u32, usize> = procs.iter().enumerate().map(|(i, p)| (p.pid, i)).collect();
    // PID reuse: a real parent was created no later than its child
    let parent: Vec<Option<usize>> = procs
        .iter()
        .enumerate()
        .map(|(i, p)| {
            let a = *by_pid.get(&p.ppid)?;
            let born = procs[a].created;
            (a != i && born != 0 && p.created != 0 && born <= p.created).then_some(a)
        })
        .collect();

    // a card qualifies with a strong signal, or install folder + publisher (score >= 3)
    let mut owner: Vec<Option<usize>> = vec![None; n];
    let mut has_tie = vec![false; n];
    for i in 0..n {
        let mut best_rank = 0;
        let mut best = None;
        let mut tie = false;
        for c in 0..m {
            let s = signal(signals[i * m + c]);
            if s.score < 3 {
                continue;
            }
            let rank = if s.strong { 200 } else { 100 } + s.score;
            if rank > best_rank {
                (best_rank, best, tie) = (rank, Some(c), false);
            } else if rank == best_rank {
                tie = true;
            }
        }
        if tie {
            has_tie[i] = true;
            for c in 0..m {
                let s = signal(signals[i * m + c]);
                if s.score >= 3 && if s.strong { 200 } else { 100 } + s.score == best_rank {
                    tied[i * m + c] = 1;
                }
            }
        } else {
            owner[i] = best;
        }
    }

    // parent relationship is only a supporting signal: it completes a single weak one, never stands alone
    let mut via_parent = vec![false; n];
    for _ in 0..4 {
        let mut changed = false;
        for i in 0..n {
            if owner[i].is_some() || has_tie[i] {
                continue;
            }
            let Some(c) = parent[i].and_then(|a| owner[a]) else { continue };
            if signal(signals[i * m + c]).score >= 2 {
                owner[i] = Some(c);
                via_parent[i] = true;
                changed = true;
            }
        }
        if !changed {
            break;
        }
    }

    // Deliberately conservative: a window or a service parent only proves a process must not be
    // called a background candidate. Essential is reserved for ancestors of the card's Main.
    let window = |i: usize| procs[i].flags & PROC_HAS_WINDOW != 0;
    let service = |i: usize| parent[i].is_some_and(|a| procs[a].flags & PROC_IS_SCM != 0);
    let packaged = |c: usize| cards[c] & CARD_PACKAGED != 0;
    let mut class = vec![UNKNOWN; n];
    let mut keep_out = vec![false; n];
    let mut has_main = vec![false; m];
    for i in 0..n {
        let Some(c) = owner[i] else { continue };
        let s = signals[i * m + c];
        let exact = s & SIG_EXACT != 0;
        if (exact && !packaged(c)) || (packaged(c) && window(i) && signal(s).strong) {
            class[i] = MAIN;
            has_main[c] = true;
        }
    }
    for i in 0..n {
        if owner[i].is_some() && class[i] != MAIN && (window(i) || service(i)) {
            keep_out[i] = true;
        }
    }
    // children of a live Main, and system components in shared folders, are not candidates
    let mut anchor: Vec<Option<usize>> = vec![None; n];
    let mut shared = vec![false; n];
    for i in 0..n {
        if owner[i].is_none() || class[i] == MAIN {
            continue;
        }
        if let Some(a) = ancestors(&parent, i).find(|&a| owner[a] == owner[i] && class[a] == MAIN) {
            keep_out[i] = true;
            anchor[i] = Some(a);
        }
        if !keep_out[i] && procs[i].flags & PROC_SHARED_DIR != 0 {
            keep_out[i] = true;
            shared[i] = true;
        }
    }
    // an ancestor of a window owner is kept out too: something visible hangs below it
    for i in 0..n {
        if owner[i].is_some() && window(i) {
            for a in ancestors(&parent, i) {
                if owner[a] == owner[i] {
                    keep_out[a] = true;
                }
            }
        }
    }
    for i in 0..n {
        if class[i] == MAIN {
            for a in ancestors(&parent, i) {
                if owner[a] == owner[i] && class[a] != MAIN {
                    class[a] = ESSENTIAL;
                }
            }
        }
    }
    for i in 0..n {
        let Some(c) = owner[i] else { continue };
        // packaged apps have no exact main exe: without a windowed process to anchor on, stay Unknown
        if class[i] == UNKNOWN && !keep_out[i] && !(packaged(c) && !has_main[c]) {
            class[i] = CANDIDATE;
        }
    }

    let index = |v: Option<usize>| v.map_or(-1, |v| v as i32);
    (0..n)
        .map(|i| {
            let why = match class[i] {
                _ if owner[i].is_none() => WHY_UNOWNED,
                MAIN => WHY_MAIN,
                ESSENTIAL => WHY_ESSENTIAL,
                CANDIDATE => WHY_CANDIDATE,
                _ if window(i) => WHY_WINDOW,
                _ if service(i) => WHY_SERVICE,
                _ if anchor[i].is_some() => WHY_MAIN_CHILD,
                _ if shared[i] => WHY_SHARED_DIR,
                _ if keep_out[i] => WHY_WINDOW_BELOW,
                _ => WHY_NO_ANCHOR,
            };
            AttrVerdict {
                parent: index(parent[i]),
                owner: index(owner[i]),
                class: class[i],
                why,
                anchor: index(anchor[i]),
                via_parent: u32::from(via_parent[i]),
            }
        })
        .collect()
}

/// # Safety
/// `procs` and `out` hold `proc_count` elements, `cards` holds `card_count` bytes, `signals` and
/// `tied` hold `proc_count * card_count` bytes. A pointer may be null when its length is 0.
pub unsafe fn attribute_all(
    procs: *const AttrProc,
    proc_count: u32,
    cards: *const u8,
    card_count: u32,
    signals: *const u8,
    tied: *mut u8,
    out: *mut AttrVerdict,
) -> i32 {
    let (n, m) = (proc_count as usize, card_count as usize);
    let Some(pairs) = n.checked_mul(m).filter(|&p| p <= i32::MAX as usize) else {
        return ffi::ERR_LIMIT;
    };
    if n > i32::MAX as usize || m > i32::MAX as usize {
        return ffi::ERR_LIMIT;
    }
    if (n != 0 && (procs.is_null() || !procs.is_aligned() || out.is_null() || !out.is_aligned()))
        || (m != 0 && cards.is_null())
        || (pairs != 0 && (signals.is_null() || tied.is_null()))
    {
        return ffi::ERR_ARG;
    }
    // SAFETY (all four): non-null and aligned when the length is nonzero (checked above), and the
    // caller promises that many elements.
    let procs = if n == 0 { &[] } else { unsafe { slice::from_raw_parts(procs, n) } };
    let cards = if m == 0 { &[] } else { unsafe { slice::from_raw_parts(cards, m) } };
    let signals = if pairs == 0 { &[] } else { unsafe { slice::from_raw_parts(signals, pairs) } };
    let mut ties = vec![0u8; pairs];
    let verdicts = attribute(procs, cards, signals, &mut ties);
    if pairs != 0 {
        // SAFETY: non-null (checked); `pairs` writable bytes by the caller's promise.
        unsafe { tied.copy_from_nonoverlapping(ties.as_ptr(), pairs) };
    }
    if n != 0 {
        // SAFETY: non-null and aligned (checked); `n` writable elements by the caller's promise.
        unsafe { out.copy_from_nonoverlapping(verdicts.as_ptr(), n) };
    }
    ffi::OK
}

#[cfg(test)]
mod tests {
    use super::*;

    fn proc_(pid: u32, ppid: u32, created: u64, flags: u32) -> AttrProc {
        AttrProc { pid, ppid, created, flags, reserved: 0 }
    }

    #[test]
    fn parent_completes_a_weak_signal_but_never_stands_alone() {
        let procs = [proc_(1, 0, 10, 0), proc_(2, 1, 20, 0), proc_(3, 1, 30, 0)];
        let mut tied = [0; 3];
        let v = attribute(&procs, &[0], &[SIG_EXACT, SIG_UNDER_DIR, 0], &mut tied);
        assert_eq!((v[0].class, v[1].owner, v[1].via_parent), (MAIN, 0, 1));
        assert_eq!((v[1].why, v[1].anchor), (WHY_MAIN_CHILD, 0));
        assert_eq!((v[2].owner, v[2].why, v[2].parent), (-1, WHY_UNOWNED, 0));
    }

    #[test]
    fn ties_are_reported_and_a_reused_pid_is_not_a_parent() {
        let procs = [proc_(1, 0, 50, 0), proc_(2, 1, 20, 0)];
        let mut tied = [0; 4];
        let v = attribute(&procs, &[0, 0], &[0, 0, SIG_EXACT, SIG_EXACT], &mut tied);
        assert_eq!(tied, [0, 0, 1, 1]);
        assert_eq!((v[1].owner, v[1].parent), (-1, -1));
    }

    #[test]
    fn a_parent_cycle_ends() {
        let procs = [proc_(1, 2, 10, PROC_HAS_WINDOW), proc_(2, 1, 10, 0)];
        let mut tied = [0; 2];
        let v = attribute(&procs, &[0], &[SIG_PACKAGE, SIG_PACKAGE], &mut tied);
        assert_eq!(v.len(), 2);
    }
}
