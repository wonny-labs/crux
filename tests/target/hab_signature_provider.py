# SPDX-License-Identifier: Apache-2.0
"""Spike: an SPSDK signature provider of type `remote` with a remote signing service stub. Offline only.

SPSDK loads this module through the entry point group `spsdk.sp` and selects it with
`Signer: type=remote;stub_key_file=<path>` in an `nxpimage hab export` configuration.

The provider hashes the data that SPSDK passes to `sign` with SHA-256 and hands only the digest to
`LocalStubSigningService.sign_digest` (algorithm `RS256`, a digest in, the raw RSA signature out).
That this matches the sign operation of any particular cloud key service is not verified. In this
spike the service is a stub over a throwaway key file that the test creates and deletes. No
cloud key service is called, and no network access is made.

The module needs SPSDK 3.13.0 and its `cryptography` dependency (tests/target/hab-requirements.txt).
It is used only by tests/build/test_hab_signing.py.
"""
import hashlib

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.hazmat.primitives.asymmetric.utils import Prehashed
from spsdk.crypto.signature_provider import SignatureProvider
from spsdk.exceptions import SPSDKError
from spsdk.utils.misc import find_file

RS256 = "RS256"


class LocalStubSigningService:
    """Stands in for the remote signing service: signs a SHA-256 digest with RSASSA-PKCS1-v1_5 (RS256)."""

    def __init__(self, key_file):
        with open(key_file, "rb") as handle:
            key = serialization.load_pem_private_key(handle.read(), password=None)
        if not isinstance(key, rsa.RSAPrivateKey):
            raise SPSDKError("the remote signing service stub supports RSA keys only")
        self._key = key

    @property
    def key_size(self):
        return self._key.key_size

    def sign_digest(self, algorithm, digest):
        if algorithm != RS256:
            raise SPSDKError(f"the remote signing service stub supports {RS256} only, not {algorithm}")
        if len(digest) != hashlib.sha256().digest_size:
            raise SPSDKError("an RS256 digest has 32 bytes")
        return self._key.sign(digest, padding.PKCS1v15(), Prehashed(hashes.SHA256()))


class RemoteSignatureProvider(SignatureProvider):
    """SPSDK signature provider: SHA-256 of the data, RS256 over the digest, raw signature out."""

    identifier = "remote"

    def __init__(self, stub_key_file, search_paths=None):
        self._service = LocalStubSigningService(find_file(stub_key_file, search_paths=search_paths))

    def sign(self, data):
        signature = self._service.sign_digest(RS256, hashlib.sha256(data).digest())
        if len(signature) != self.signature_length:
            raise SPSDKError("the signing service returned a signature of the wrong length")
        return signature

    @property
    def signature_length(self):
        return self._service.key_size // 8
