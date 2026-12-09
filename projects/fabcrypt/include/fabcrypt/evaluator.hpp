// FabCrypt: the authorized evaluator. The only role in this pipeline that
// ever calls decrypt() -- in a real deployment this is the one process that
// holds the secret key, and it is a single point of trust: see
// docs/THREAT_MODEL.md for exactly what that does and does not mean
// (notably, a compromised or colluding evaluator sees everything).

#ifndef FABCRYPT_EVALUATOR_HPP
#define FABCRYPT_EVALUATOR_HPP

#include "fabcrypt/backend.hpp"

namespace fabcrypt {

class Evaluator {
public:
    explicit Evaluator(const CkksBackend& backend) : backend_(backend) {}

    std::vector<double> reveal(const Ciphertext& aggregate, std::size_t slot_count) const {
        return backend_.decrypt(aggregate, slot_count);
    }

private:
    const CkksBackend& backend_;
};

}  // namespace fabcrypt

#endif  // FABCRYPT_EVALUATOR_HPP
