//! Quick-search ranking (was a lambda in scripts/src/appcore.cpp). Lower comes first.

use crate::item::{contains, lower};

const SPACE: u16 = b' ' as u16;

/// Exact name, then prefix, then word prefix, then substring, then anything else that matched
/// (target, tags). A favourite goes first within its class.
pub fn rank(name: &[u16], needle: &[u16], favorite: bool) -> i32 {
    let (n, q) = (lower(name), lower(needle));
    let class = if n == q {
        0
    } else if n.starts_with(&q) {
        1
    } else if contains(&n, &[&[SPACE][..], &q].concat()) {
        2
    } else if contains(&n, &q) {
        3
    } else {
        4
    };
    class * 2 + i32::from(!favorite)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn w(text: &str) -> Vec<u16> {
        text.encode_utf16().collect()
    }

    #[test]
    fn classes_and_favourites() {
        let q = w("Pad");
        let ranks: Vec<i32> =
            ["pad", "padlock", "my pad", "keypad", "other"].iter().map(|n| rank(&w(n), &q, false)).collect();
        assert_eq!(ranks, [1, 3, 5, 7, 9]);
        assert_eq!(rank(&w("padlock"), &q, true), 2);
    }
}
