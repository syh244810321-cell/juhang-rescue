FROM m.daocloud.io/docker.io/library/eclipse-temurin:17-jre-jammy
WORKDIR /app
RUN mkdir -p /data/camera /data/tts-out && chown -R 10001:10001 /app /data
COPY release/rescue-command-backend.jar /app/app.jar
USER 10001:10001
EXPOSE 8080
ENTRYPOINT ["java", "-jar", "/app/app.jar"]
