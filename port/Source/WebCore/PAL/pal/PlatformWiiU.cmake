# PAL for the Wii U: digests from OpenSSL, the generic clock, and no system beep.
list(APPEND PAL_SOURCES
    crypto/openssl/CryptoDigestOpenSSL.cpp

    system/ClockGeneric.cpp
    system/wiiu/SoundWiiU.cpp

    text/KillRing.cpp
)

list(APPEND PAL_LIBRARIES OpenSSL::Crypto)
