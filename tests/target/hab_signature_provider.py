# SPDX-License-Identifier: Apache-2.0
"""A test-only SPSDK signature provider for HAB signing, with a stub of a remote signing service.

SPSDK loads this module through the entry point group `spsdk.sp` and selects the provider with the
signer string `type=test_remote;key_file=<path>`, for example in
`hab_sign_image.py sign --csf-signer ... --img-signer ...`.

The provider hashes the data that SPSDK passes to `sign` with SHA-256 and hands only the digest to
`StubSigningService.sign_digest` (algorithm `RS256`: a SHA-256 digest in, the raw RSASSA-PKCS1-v1_5
signature out), as a client of a remote signing service would. The stub signs with a throwaway key file
that a test creates and deletes. It calls no service and makes no network access; it is not for
release signing. Whether the sign call matches that of any particular key service is not verified.

It needs SPSDK and its `cryptography` dependency (tests/target/hab-requirements.txt). It is used only
by tests/build/hab_signature_provider_spsdk/test_hab_signing.py.
"""
import hashlib

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.hazmat.primitives.asymmetric.utils import Prehashed
from spsdk.crypto.signature_provider import SignatureProvider
from spsdk.exceptions import SPSDKError
from spsdk.utils.misc import find_file

RS256 = "RS256"
DIGEST_SIZE = hashlib.sha256().digest_size


class StubSigningService:
    """Stands in for a remote signing service: signs a SHA-256 digest with RSASSA-PKCS1-v1_5 (RS256)."""

    def __init__(self, key_file):
        with open(key_file, "rb") as handle:
            key = serialization.load_pem_private_key(handle.read(), password=None)
        if not isinstance(key, rsa.RSAPrivateKey):
            raise SPSDKError("the signing service stub supports RSA keys only")
        self._key = key

    @property
    def key_size(self):
        return self._key.key_size

    @property
    def public_numbers(self):
        """What a remote service publishes of its key: the RSA public numbers."""
        return self._key.public_key().public_numbers()

    def sign_digest(self, algorithm, digest):
        if algorithm != RS256:
            raise SPSDKError(f"the signing service stub supports {RS256} only, not {algorithm}")
        if len(digest) != DIGEST_SIZE:
            raise SPSDKError(f"an {RS256} digest has {DIGEST_SIZE} bytes, not {len(digest)}")
        return self._key.sign(digest, padding.PKCS1v15(), Prehashed(hashes.SHA256()))


class TestRemoteSignatureProvider(SignatureProvider):
    """SPSDK signature provider: SHA-256 of the data, RS256 over the digest by the service, raw signature out."""

    identifier = "test_remote"
    __test__ = False  # a provider, not a test case, whatever a test runner makes of its name

    def __init__(self, key_file, search_paths=None):
        self._service = StubSigningService(find_file(key_file, search_paths=search_paths))

    def sign(self, data):
        signature = self._service.sign_digest(RS256, hashlib.sha256(data).digest())
        if len(signature) != self.signature_length:
            raise SPSDKError("the signing service returned a signature of the wrong length")
        return signature

    @property
    def signature_length(self):
        return self._service.key_size // 8

    def verify_public_key(self, public_key):
        """Whether public_key, an SPSDK public key, is the service's key. SPSDK 3.14.1 does not call this in
        HAB signing, so the signing tool's check after signing stays required."""
        key = getattr(public_key, "key", None)
        return isinstance(key, rsa.RSAPublicKey) and key.public_numbers() == self._service.public_numbers
