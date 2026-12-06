"""R22G board-to-world attitude. Right-handed board frame: +Z out of the component face."""
import math


def multiply(a, b):
    w, x, y, z = a
    v, i, j, k = b
    return (w*v-x*i-y*j-z*k, w*i+x*v+y*k-z*j,
            w*j-x*k+y*v+z*i, w*k+x*j-y*i+z*v)


def from_angles(roll, pitch, yaw=0.0):
    cr, cp, cy = (math.cos(v / 2) for v in (roll, pitch, yaw))
    sr, sp, sy = (math.sin(v / 2) for v in (roll, pitch, yaw))
    return (cr*cp*cy+sr*sp*sy, sr*cp*cy-cr*sp*sy,
            cr*sp*cy+sr*cp*sy, cr*cp*sy-sr*sp*cy)


def norm(v):
    return math.sqrt(sum(i*i for i in v))


class Attitude:
    """Gyro propagation with a gravity correction and a stationary gyro bias estimate."""

    def __init__(self):
        self.q = (1.0, 0.0, 0.0, 0.0)
        self.stamp = None
        self.bias = [0.0, 0.0, 0.0]
        self.still_seconds = 0.0
        self.generation = 0

    def update(self, stamp, raw):
        # U12 pin 1 is at the lower left in the top PCB view. Bosch Fig. 12
        # puts sensor +X left and +Y down in this R22G placement.
        sign = (-1, -1, 1)
        accel = [raw[i]*sign[i]*3/32768 for i in range(3)]
        gyro = [raw[3+i]*sign[i]*500/32768 for i in range(3)]
        magnitude = norm(accel)
        dt = None if self.stamp is None else ((stamp-self.stamp) & 0xffffffff) / 1000
        self.stamp = stamp
        if dt is None or dt > 0.12:
            # An old BENCH may miss a run of pairs. Reacquire tilt from gravity;
            # do not integrate a single endpoint gyro rate across that missing time.
            new_origin = dt is None or dt > 2.5
            w, x, y, z = self.q
            yaw = 0.0 if new_origin else math.atan2(2*(w*z+x*y), 1-2*(y*y+z*z))
            if new_origin or abs(magnitude-1) < 0.15:
                roll = math.atan2(accel[1], accel[2])
                pitch = math.atan2(-accel[0], math.hypot(accel[1], accel[2]))
                self.q = from_angles(roll, pitch, yaw)
            self.still_seconds = 0.0
            if new_origin:
                self.generation += 1
        elif dt > 0:
            stationary = abs(magnitude-1) < 0.035 and norm(gyro) < 0.75
            self.still_seconds = self.still_seconds+dt if stationary else 0.0
            if self.still_seconds > 0.6:
                gain = -math.expm1(-dt/2.5)
                self.bias = [b+gain*(v-b) for b, v in zip(self.bias, gyro)]
            omega = [math.radians(v-b) for v, b in zip(gyro, self.bias)]
            w, x, y, z = self.q
            # Predicted world-up, expressed in the board frame.
            up = (2*(x*z-w*y), 2*(w*x+y*z), 1-2*(x*x+y*y))
            trust = max(0.0, 1-abs(magnitude-1)/0.14)
            if trust and magnitude > 0:
                ax, ay, az = (v/magnitude for v in accel)
                error = (ay*up[2]-az*up[1], az*up[0]-ax*up[2], ax*up[1]-ay*up[0])
                omega = [v+1.9*trust*e for v, e in zip(omega, error)]
            speed = norm(omega)
            if speed:
                half = speed*dt/2
                scale = math.sin(half)/speed
                q = multiply(self.q, (math.cos(half), *(v*scale for v in omega)))
                length = norm(q)
                self.q = tuple(v/length for v in q)
        return dict(q=self.q, acc=accel, gyro=gyro, reference=self.generation)
