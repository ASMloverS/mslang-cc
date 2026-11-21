// fib returns the nth Fibonacci number using recursion.
func fib(n) {
    if n < 2 {
        return n
    }
    return fib(n - 1) + fib(n - 2)
}

greeting := "greeting"
