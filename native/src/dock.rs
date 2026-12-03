//! Pointer-intent decisions of the edge dock (was scripts/src/dockguard.cpp). C++ measures the
//! pointer and keeps the timers; these two functions judge what it measured.

pub const IN_EDGE: u32 = 1 << 0;
pub const BUTTON_HELD: u32 = 1 << 1;
pub const AT_WALL: u32 = 1 << 2;
pub const CALM_APP: u32 = 1 << 3;
pub const IN_DOCK: u32 = 1 << 4;
pub const APPROACHING: u32 = 1 << 5;

pub const STAY: i32 = 0;
pub const HIDE: i32 = 1;
pub const AWAY: i32 = 2;

const TICK_MS: f64 = 100.0;
const OPEN_SCORE: f64 = 300.0;
const CALM_OPEN_SCORE: f64 = 700.0;
const SWEEP_SPEED: f64 = 900.0;
const BROWSE_SPEED: f64 = 250.0;
const LEAVE_SPEED: f64 = 700.0;
const AWAY_MS: i64 = 500;
const LEAVE_MS: i64 = 150;
const HEADING_PX: f64 = 160.0;
const FAR_PX: f64 = 350.0;
const NEAR_PX: f64 = 90.0;

/// One tick of evidence that the pointer wants the dock: the new score, and whether to open now
/// (which resets the score).
pub fn intent(score: f64, speed: f64, facts: u32) -> (f64, bool) {
    if facts & IN_EDGE == 0 || facts & BUTTON_HELD != 0 {
        return ((score - 2.0 * TICK_MS).max(0.0), false);
    }
    let gain = if speed > SWEEP_SPEED {
        -TICK_MS
    } else if speed > BROWSE_SPEED {
        TICK_MS / 3.0
    } else if facts & AT_WALL != 0 {
        2.0 * TICK_MS
    } else {
        TICK_MS
    };
    let score = (score + gain).max(0.0);
    let needed = if facts & CALM_APP != 0 { CALM_OPEN_SCORE } else { OPEN_SCORE };
    if score < needed {
        (score, false)
    } else {
        (0.0, true)
    }
}

/// Should a dock revealed over a full-screen app go away? `away_ms` is how long the pointer has
/// been off it, negative when the clock is not running. AWAY means "keep counting".
pub fn leave(facts: u32, distance: f64, speed: f64, away_ms: i64) -> i32 {
    let held = facts & BUTTON_HELD != 0;
    let heading = !held && facts & APPROACHING != 0 && distance < HEADING_PX;
    if facts & (IN_DOCK | IN_EDGE) != 0 || heading {
        STAY
    } else if held && distance > NEAR_PX {
        HIDE
    } else {
        let limit = if speed > LEAVE_SPEED || distance > FAR_PX { LEAVE_MS } else { AWAY_MS };
        if away_ms >= limit {
            HIDE
        } else {
            AWAY
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn resting_opens_sooner_at_the_wall_and_later_for_calm_apps() {
        let ticks = |facts| {
            let (mut score, mut n) = (0.0, 0);
            loop {
                n += 1;
                let (next, open) = intent(score, 0.0, facts);
                if open {
                    return n;
                }
                score = next;
            }
        };
        assert_eq!(ticks(IN_EDGE), 3);
        assert_eq!(ticks(IN_EDGE | AT_WALL), 2);
        assert_eq!(ticks(IN_EDGE | CALM_APP), 7);
        assert_eq!(intent(250.0, 1000.0, IN_EDGE), (150.0, false));
        assert_eq!(intent(150.0, 0.0, IN_EDGE | BUTTON_HELD), (0.0, false));
    }

    #[test]
    fn leaving() {
        assert_eq!(leave(IN_DOCK, 0.0, 0.0, -1), STAY);
        assert_eq!(leave(APPROACHING, 100.0, 0.0, -1), STAY);
        assert_eq!(leave(BUTTON_HELD, 100.0, 0.0, -1), HIDE);
        assert_eq!(leave(0, 100.0, 0.0, -1), AWAY);
        assert_eq!(leave(0, 100.0, 0.0, 200), AWAY);
        assert_eq!(leave(0, 400.0, 0.0, 200), HIDE);
        assert_eq!(leave(0, 100.0, 0.0, 500), HIDE);
    }
}
