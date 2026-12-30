// Lightweight in-memory rate limiters (fixed/sliding window for HTTP, token bucket for UDP).

export class FixedWindowRateLimiter {
  constructor(windowMs, maxRequests) {
    this.windowMs = windowMs;
    this.maxRequests = maxRequests;
    this.buckets = new Map();
  }

  allow(key, now = Date.now()) {
    let entry = this.buckets.get(key);
    if (!entry || now >= entry.resetAt) {
      entry = { count: 1, resetAt: now + this.windowMs };
      this.buckets.set(key, entry);
      return { allowed: true, remaining: Math.max(0, this.maxRequests - 1), resetAt: entry.resetAt };
    }
    if (entry.count >= this.maxRequests) {
      return { allowed: false, remaining: 0, resetAt: entry.resetAt };
    }
    entry.count++;
    return { allowed: true, remaining: Math.max(0, this.maxRequests - entry.count), resetAt: entry.resetAt };
  }

  prune(now = Date.now()) {
    for (const [k, entry] of this.buckets) {
      if (now >= entry.resetAt) {
        this.buckets.delete(k);
      }
    }
  }
}

export class TokenBucketRateLimiter {
  constructor(ratePerSec, burst) {
    this.ratePerMs = ratePerSec / 1000;
    this.burst = burst;
    this.buckets = new Map();
  }

  allow(key, now = Date.now()) {
    let entry = this.buckets.get(key);
    if (!entry) {
      entry = { tokens: this.burst - 1, lastRefill: now };
      this.buckets.set(key, entry);
      return true;
    }
    const elapsed = Math.max(0, now - entry.lastRefill);
    if (elapsed > 0) {
      entry.tokens = Math.min(this.burst, entry.tokens + elapsed * this.ratePerMs);
      entry.lastRefill = now;
    }
    if (entry.tokens < 1) {
      return false;
    }
    entry.tokens -= 1;
    return true;
  }

  prune(maxIdleMs = 60_000, now = Date.now()) {
    for (const [k, entry] of this.buckets) {
      if (now - entry.lastRefill > maxIdleMs) {
        this.buckets.delete(k);
      }
    }
  }
}
