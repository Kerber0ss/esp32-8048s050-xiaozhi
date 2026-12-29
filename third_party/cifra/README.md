# Cifra PBKDF2 dependency

These files are the SHA-256, HMAC and PBKDF2 subset of [Cifra](https://github.com/ctz/cifra/tree/90f763141b7930609f1888e118064df4e836ecc8), at commit `90f763141b7930609f1888e118064df4e836ecc8`. The upstream CC0 dedication is in `COPYING`.

The panel uses this implementation only to verify and migrate legacy `access_v1` records with PBKDF2-HMAC-SHA256 (600,000 iterations, existing salt and digest sizes). New panel passwords are stored as plaintext in `access_v2`; other firmware security operations still use ESP-IDF Mbed TLS.

The local changes use Cifra's existing `mem_clean` to clear PBKDF2 and HMAC temporary state and SHA-256 finalization state. The PBKDF2 block function is kept in a separate stack frame, and the tiny assertion undefines any assertion already provided by libc.

On ESP-IDF, the PBKDF2 loop sleeps for one RTOS tick every 4,096 iterations so that idle tasks can run while the low-priority panel worker is computing.

The context, block and digest bounds are sized for this SHA-224/SHA-256 subset. The panel checks those bounds at compile time.
