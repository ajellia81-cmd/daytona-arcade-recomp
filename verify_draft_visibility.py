"""Require an unauthenticated 404. Honor explicit GitHub throttling; fail closed."""
import re
import sys
import time
from urllib.error import HTTPError, URLError
from urllib.request import HTTPRedirectHandler, Request, build_opener


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


def verify(url, opener, now=time.time, sleep=time.sleep):
    # Only run against the exact intended release or asset API on GitHub.
    if not re.fullmatch(r"https://api\.github\.com/repos/[\w.-]+/[\w.-]+/releases/(?:assets/)?[0-9]+", url, re.ASCII):
        raise ValueError("Unexpected draft probe URL")
    budget = 3700  # One full anonymous primary-rate-limit window, plus clock skew
    for attempt in range(3):
        req = Request(url, headers={"Accept": "application/octet-stream" if "/assets/" in url else "application/vnd.github+json",
                                    "User-Agent": "Daytona-private-draft-visibility-check"})
        # No Authorization, cookies, or redirects; ignore response bodies except
        # bounded inspection of a 403/429 to identify explicit throttling.
        try:
            with opener.open(req, timeout=15) as response:
                code, headers, body = response.status, response.headers, b""
        except HTTPError as err:
            with err:
                code, headers = err.code, err.headers
                body = err.read(4096).lower() if err.code in (403, 429) else b""
        if code == 404:
            print("Anonymous GitHub API: HTTP 404 verified")
            return
        if code not in (403, 429):
            raise ValueError(f"Anonymous GitHub API returned HTTP {code}; 404 required")
        remaining = headers.get("X-RateLimit-Remaining", "")
        reset = headers.get("X-RateLimit-Reset", "")
        after = headers.get("Retry-After", "")
        print(f"Anonymous GitHub API: HTTP {code}; rate-limit-remaining={remaining if remaining.isascii() and remaining.isdecimal() else 'unreported'}", flush=True)
        delay = 0
        if after.isascii() and after.isdecimal():
            delay = int(after) + 1
        if remaining == "0":
            if not (reset.isascii() and reset.isdecimal()):
                raise ValueError("Primary rate limit without reset time; stopping")
            delay = max(delay, int(int(reset) - now()) + 2, 1)
        elif not delay and (code == 429 or b"secondary rate limit" in body):
            delay = 60 * (2 ** attempt)
        if not delay or delay > budget or attempt == 2:
            raise ValueError(f"Cannot confirm anonymous HTTP 404; required wait={delay}s, remaining budget={budget}s, attempt={attempt + 1}")
        print(f"GitHub explicitly throttled the probe; waiting {delay}s before repeat", flush=True)
        sleep(delay)
        budget -= delay
    raise AssertionError("unreachable")


if __name__ == "__main__":
    try:
        verify(sys.argv[1], build_opener(NoRedirect()))
    except (ValueError, URLError, TimeoutError) as err:
        sys.exit(f"Private draft verification stopped: {err}")
