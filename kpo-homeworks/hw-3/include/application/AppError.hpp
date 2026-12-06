#ifndef APPERROR_HPP
#define APPERROR_HPP

#include <stdexcept>
#include <string>

class AppError : public std::runtime_error {
public:
    AppError(int status, const std::string& message) : std::runtime_error(message), status_(status) {}
    [[nodiscard]] int status() const noexcept { return status_; }

private:
    int status_;
};

#endif
