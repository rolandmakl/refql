int probe(const char* options);

// Keep a link-time dependency on the workload without touching a database.
int main()
{
    auto* volatile address = &probe;
    return address == nullptr;
}
