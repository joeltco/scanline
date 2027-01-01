#include "art.h"
#include "update.h"
#include <assert.h>
#include <stdio.h>
art_job art;
static unsigned char image[MAX_DOL];
static int always_cancel(unsigned bytes) { (void)bytes; return 1; }
static int never_cancel(unsigned bytes) { (void)bytes; return 0; }
static int bg_fetch_shared(const char *a, void *d, size_t n) {
    return github_fetch_bg(a, d, n, 0, never_cancel);
}
static int bg_fetch_own(const char *a, void *d, size_t n) {
    return github_fetch_bg(a, d, n, 1, never_cancel);
}
static int bg_fetch_cancelled(const char *a, void *d, size_t n) {
    return github_fetch_bg(a, d, n, 0, always_cancel);
}
int main(void) {
    size_t n;
    Release release;
    assert(github_config());
    assert(select_image(image, &n) == 0);
    /* Verify background fetch (shared net, own net, and immediate cancel) over BearSSL TLS 1.2 */
    assert(check_release(&release, bg_fetch_cancelled) == -2);
    assert(check_release(&release, bg_fetch_shared) == 1);
    assert(number(release.version) == 20406);
    assert(check_release(&release, bg_fetch_own) == 1);
    assert(number(release.version) == 20406);
    /* Full foreground v2.4.5 -> v2.4.6 trial, rollback, and confirmation */
    assert(check_release(&release, github_fetch) == 1);
    assert(number(release.version) == 20406);
    assert(!install_release(&release, github_fetch, image, MAX_DOL));
    assert(staged_image(&release, image));
    assert(select_image(image, &n) == 1);
    assert(select_image(image, &n) == 0);
    assert(!install_release(&release, github_fetch, image, MAX_DOL));
    assert(select_image(image, &n) == 1);
    assert(confirm_image(20406));
    assert(select_image(image, &n) == 1);
    puts("TLS, redirects, bg-check, signed v2.4.5->v2.4.6 trial, recovery and confirmation passed");
}
