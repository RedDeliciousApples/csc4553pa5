#include <openssl/evp.h>
#include <stdio.h>

int main(void)
{
    unsigned char plaintext[256] = "Hello STM32 AES!";
    unsigned char ciphertext[sizeof plaintext + EVP_MAX_BLOCK_LENGTH];
    unsigned char key[32];
    unsigned char tweak[16] = {7};  /* Logical disk block 7 */
    int written = 0;
    int final = 0;

    for (size_t i = 0; i < sizeof key; i++)
        key[i] = (unsigned char)i;  /* Fixed key for this test */

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int ok = ctx != NULL &&
        EVP_EncryptInit_ex(ctx, EVP_aes_128_xts(), NULL, key, tweak) == 1 &&
        EVP_EncryptUpdate(ctx, ciphertext, &written,
                          plaintext, sizeof plaintext) == 1 &&
        EVP_EncryptFinal_ex(ctx, ciphertext + written, &final) == 1;
    EVP_CIPHER_CTX_free(ctx);

    if (!ok || written + final != (int)sizeof plaintext) {
        fputs("Encryption failed or returned an unexpected length\n", stderr);
        return 1;
    }

    for (size_t i = 0; i < 16; i++)
        printf("%02x", (unsigned int)ciphertext[i]);
    putchar('\n');
    return 0;
}