#include "art.h"
#include "update.h"
#include <assert.h>
#include <stdio.h>
art_job art;
static unsigned char image[MAX_DOL];
int main(void) {
    size_t n;
    Release release;
    assert(github_config());
    assert(select_image(image, &n) == 0);
    assert(check_release(&release, github_fetch) == 1);
    assert(number(release.version) == 20309);
    assert(!install_release(&release, github_fetch, image, MAX_DOL));
    assert(staged_image(&release, image));
    assert(select_image(image, &n) == 1);
    assert(select_image(image, &n) == 0);
    assert(!install_release(&release, github_fetch, image, MAX_DOL));
    assert(select_image(image, &n) == 1);
    assert(confirm_image(20309));
    assert(select_image(image, &n) == 1);
    puts("TLS, redirects, signed trial, recovery and confirmation passed");
}
