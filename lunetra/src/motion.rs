use std::time::Instant;

// Damped harmonic motion, sampled analytically so slow frames don't change the path.
#[derive(Clone, Copy, Default)]
struct Axis {
    offset: f64,
    velocity: f64,
}

impl Axis {
    fn sample(self, t: f64) -> Self {
        let decay = 16.0;
        let rate = 12.0;
        let (sin, cos) = (t * rate).sin_cos();
        let envelope = (-decay * t).exp();
        let a = self.offset;
        let b = (self.velocity + decay * a) / rate;
        let offset = envelope * (a * cos + b * sin);
        Self {
            offset,
            velocity: envelope * rate * (b * cos - a * sin) - decay * offset,
        }
    }
}

pub struct Travel {
    start: Instant,
    axes: [Axis; 2],
}

impl Travel {
    pub fn retarget(previous: Option<&Self>, old: [i32; 4], new: [i32; 4]) -> Self {
        let start = Instant::now();
        let axes = std::array::from_fn(|i| {
            let mut axis = previous
                .map(|p| p.axes[i].sample((start - p.start).as_secs_f64()))
                .unwrap_or_default();
            axis.offset += (old[i] - new[i]) as f64;
            axis
        });
        Self { start, axes }
    }

    pub fn frame(&self, bounds: [i32; 4]) -> ([i32; 2], bool) {
        let t = self.start.elapsed().as_secs_f64();
        let done = t >= 0.5;
        let point = std::array::from_fn(|i| {
            bounds[i]
                + if done {
                    0
                } else {
                    self.axes[i].sample(t).offset.round() as i32
                }
        });
        (point, done)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn spatial_spring_retains_velocity_and_settles() {
        let a = Axis {
            offset: 1600.,
            velocity: 320.,
        };
        assert_eq!(a.sample(0.).velocity, 320.);
        assert_eq!(a.sample(0.).offset, 1600.);
        assert!(a.sample(0.25).offset < 0.);
        assert!(a.sample(0.5).offset.abs() < 1.);
    }
}
