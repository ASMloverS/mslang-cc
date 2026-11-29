try {
    raise ValueError("original")
} except ValueError as e {
    raise RuntimeError("wrapped") from e
}
