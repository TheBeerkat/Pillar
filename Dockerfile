FROM frebib/alpine-cmake:3.6 AS build
WORKDIR /app
COPY . .
RUN cmake . && make

FROM alpine:3.23 AS final
WORKDIR /app
COPY --from=build /app/main .
CMD ["/app/main", "::", "8082", "8081"]
