#include <cstdio>
int main() {
    int count = 0;
    for (int n = 2; n <= 300000; n++) {
        bool prime = true;
        int d = 2;
        while (d * d <= n && prime) {
            if (n % d == 0) prime = false;
            d = d + 1;
        }
        if (prime) count = count + 1;
    }
    std::printf("%d\n", count);
    return 0;
}
