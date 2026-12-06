/*
 * MatrixOS user account
 *
 * One account (username + password) stored in its own disk sector,
 * just below MatrixFS. The password is never stored: only a salted,
 * repeatedly hashed SHA-256 of it. Checking a password means hashing
 * what was typed the same way and comparing the results.
 *
 * Without a disk there is nowhere to keep an account, so MatrixOS runs
 * in guest mode instead.
 */
#include "../include/matrixos.h"

#define ACCOUNT_SECTOR   13304          /* (until 4.9 it was 1020, which the kernel grew into) */
#define OLD_ACCOUNT_SECTOR 1020
#define ACCOUNT_VERSION  1
#define HASH_ROUNDS      2000      /* makes guessing passwords slow */

struct account_record
{
    char magic[4];                         /* "MXAC" */
    unsigned int version;
    char username[ACCOUNT_NAME_MAX + 1];
    unsigned char salt[16];
    unsigned char hash[32];
    unsigned char reserved[512 - 8 - (ACCOUNT_NAME_MAX + 1) - 16 - 32];
} __attribute__((packed));

static struct account_record record;
static int account_loaded = 0;
static unsigned int entropy = 0x9E3779B9;

static void hash_password(const char *password, const unsigned char salt[16],
                          unsigned char out[32])
{
    struct sha256_context ctx;
    int length = 0;

    while (password[length])
        length++;

    sha256_init(&ctx);
    sha256_update(&ctx, salt, 16);
    sha256_update(&ctx, password, length);
    sha256_final(&ctx, out);

    for (int i = 0; i < HASH_ROUNDS; i++)
    {
        sha256_init(&ctx);
        sha256_update(&ctx, out, 32);
        sha256_update(&ctx, salt, 16);
        sha256_final(&ctx, out);
    }
}

/*
 * Mix in anything unpredictable (timer ticks, key timing, mouse
 * movement). Used to make each salt unique.
 */
void account_add_entropy(unsigned int value)
{
    entropy ^= value + 0x9E3779B9 + (entropy << 6) + (entropy >> 2);
}

static void make_salt(unsigned char salt[16])
{
    struct sha256_context ctx;
    unsigned char digest[32];
    int h, m, s;

    rtc_read(&h, &m, &s);
    account_add_entropy(timer_ticks());
    account_add_entropy((unsigned int)(h * 3600 + m * 60 + s));

    sha256_init(&ctx);
    sha256_update(&ctx, &entropy, sizeof(entropy));
    sha256_final(&ctx, digest);

    for (int i = 0; i < 16; i++)
        salt[i] = digest[i];
}

int account_persistent(void)
{
    return ata_present();
}

/* Read the account from disk. Returns 1 if one exists. */
int account_load(void)
{
    account_loaded = 0;

    if (!account_persistent())
        return 0;

    if (!ata_read(ACCOUNT_SECTOR, 1, &record))
        return 0;

    /* Moved here in 4.9: bring the account over from where it was. */
    if (record.magic[0] != 'M' || record.magic[1] != 'X' ||
        record.magic[2] != 'A' || record.magic[3] != 'C')
    {
        if (ata_read(OLD_ACCOUNT_SECTOR, 1, &record) &&
            record.magic[0] == 'M' && record.magic[1] == 'X' &&
            record.magic[2] == 'A' && record.magic[3] == 'C')
            ata_write(ACCOUNT_SECTOR, 1, &record);
    }

    if (record.magic[0] != 'M' || record.magic[1] != 'X' ||
        record.magic[2] != 'A' || record.magic[3] != 'C' ||
        record.version != ACCOUNT_VERSION ||
        record.username[0] == 0)
    {
        return 0;
    }

    record.username[ACCOUNT_NAME_MAX] = 0;
    account_loaded = 1;
    return 1;
}

int account_exists(void)
{
    return account_loaded;
}

const char *account_username(void)
{
    return account_loaded ? record.username : "Guest";
}

int account_create(const char *username, const char *password)
{
    unsigned char *p = (unsigned char *)&record;

    for (unsigned int i = 0; i < sizeof(record); i++)
        p[i] = 0;

    record.magic[0] = 'M';
    record.magic[1] = 'X';
    record.magic[2] = 'A';
    record.magic[3] = 'C';
    record.version = ACCOUNT_VERSION;

    for (int i = 0; i < ACCOUNT_NAME_MAX && username[i]; i++)
        record.username[i] = username[i];

    make_salt(record.salt);
    hash_password(password, record.salt, record.hash);

    if (!ata_write(ACCOUNT_SECTOR, 1, &record))
        return 0;

    account_loaded = 1;
    return 1;
}

int account_check_password(const char *password)
{
    unsigned char hash[32];
    unsigned char difference = 0;

    if (!account_loaded)
        return 0;

    hash_password(password, record.salt, hash);

    /* Compare every byte (don't stop early). */
    for (int i = 0; i < 32; i++)
        difference |= hash[i] ^ record.hash[i];

    return difference == 0;
}

/* Change the username (the password stays the same). */
int account_rename(const char *username)
{
    if (!account_loaded || !username[0])
        return 0;

    for (int i = 0; i <= ACCOUNT_NAME_MAX; i++)
        record.username[i] = 0;

    for (int i = 0; i < ACCOUNT_NAME_MAX && username[i]; i++)
        record.username[i] = username[i];

    return ata_write(ACCOUNT_SECTOR, 1, &record);
}

/* Change the password; the current one must be right. New salt too. */
int account_change_password(const char *current, const char *new_password)
{
    if (!account_check_password(current))
        return 0;

    make_salt(record.salt);
    hash_password(new_password, record.salt, record.hash);

    return ata_write(ACCOUNT_SECTOR, 1, &record);
}
