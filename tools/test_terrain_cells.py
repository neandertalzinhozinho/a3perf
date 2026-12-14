"""Offline model of terrain cell writes. No engine addresses or live objects."""
from itertools import product


def update(byte, upper, increment):
    shift = 4 if upper else 0
    count = (byte >> shift) & 15
    if (increment and count == 15) or (not increment and count == 0):
        return byte
    return byte + ((1 if increment else -1) << shift)


def replay():
    collisions = 0
    cases = 0
    for initial, low_up, high_up in product(range(256), (False, True), (False, True)):
        low = update(initial, False, low_up)
        high = update(initial, True, high_up)
        ordered = update(low, True, high_up)
        expected = min(15, max(0, (initial & 15) + (1 if low_up else -1)))
        expected += 16 * min(15, max(0, (initial >> 4) + (1 if high_up else -1)))
        if ordered != expected or update(high, False, low_up) != expected:
            raise AssertionError((initial, low_up, high_up))
        # Both read the same original byte. Either stale store can be last.
        collisions += int(low != expected) + int(high != expected)
        cases += 2
    if collisions != 1920 or cases != 2048:
        raise AssertionError((collisions, cases))
    # Saturation makes opposite updates on the same counter order-sensitive.
    for initial in (0, 255):
        for upper in (False, True):
            a = update(update(initial, upper, True), upper, False)
            b = update(update(initial, upper, False), upper, True)
            if a == b:
                raise AssertionError("lost saturation ordering")
    print(f"PASS ordered updates; {collisions}/{cases} stale-store schedules lose a change")


if __name__ == "__main__":
    replay()
