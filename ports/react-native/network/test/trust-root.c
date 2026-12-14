// Test only: adds a DER certificate to the machine's trusted roots, so the
// TLS checks can use a local authority. Run inside a throwaway Wine prefix.
// trust-root <root.der>
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <wincrypt.h>

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    FILE *file = fopen(argv[1], "rb");
    if (!file) return 2;
    BYTE der[16384];
    DWORD size = (DWORD)fread(der, 1, sizeof der, file);
    fclose(file);
    HCERTSTORE store = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_LOCAL_MACHINE, L"ROOT");
    if (!store || !CertAddEncodedCertificateToStore(store, X509_ASN_ENCODING, der, size, CERT_STORE_ADD_REPLACE_EXISTING, NULL)) {
        printf("could not trust the test root: %lu\n", GetLastError());
        return 1;
    }
    CertCloseStore(store, 0);
    return 0;
}
