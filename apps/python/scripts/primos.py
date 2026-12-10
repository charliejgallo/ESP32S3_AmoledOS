# @name Primos
#
# A script that only prints: the watch shows its output as a terminal
# would, with ■ to stop it while it runs, and ↻ and ✕ when it ends.
import time

t0 = time.ticks_ms()
primes = []
n = 2
while len(primes) < 120:
    if all(n % p for p in primes if p * p <= n):
        primes.append(n)
    n += 1

print("The first %d primes:" % len(primes))
for i in range(0, len(primes), 6):
    print("".join("%5d" % p for p in primes[i:i + 6]))
print("in %d ms" % time.ticks_diff(time.ticks_ms(), t0))
