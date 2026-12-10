#include <cstdio>
int main() {
    int n = 20000000;
    int acc = 0;
    for (int i = 1; i <= n; i++) {
        int x = i % 1000;
        acc = (acc + x * x) % 1000000007;
    }
    std::printf("%d\n", acc);
    return 0;
}
