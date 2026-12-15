// Imported with `import rust::native_rust`. Only #[no_mangle] extern "C"
// functions are exported; the compiler extracts their declarations.

#[no_mangle]
pub extern "C" fn rust_add(a: i32, b: i32) -> i32 {
    a + b
}

#[no_mangle]
pub extern "C" fn rust_mul(a: i64, b: i64) -> i64 {
    a * b
}

// Not exported: no #[no_mangle], so no declaration is generated.
pub extern "C" fn hidden(x: i32) -> i32 {
    x
}
